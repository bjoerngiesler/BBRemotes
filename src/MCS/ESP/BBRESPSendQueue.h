#if !defined(BBRESPSENDQUEUE_H)
#define BBRESPSENDQUEUE_H

#include "../BBRMPacket.h"
#include "../../BBRTypes.h"
#include <deque>

namespace bb {
namespace rmt {

/*!
    The ESP-NOW send queue: only one packet at a time is with the Wi-Fi library, the next one follows when the result of
    the one before is there.

    A bug in the library (ESP-IDF 5.5 to 6.1 at least, issues 18682 and 19269 of espressif/esp-idf) loses packets handed
    over while it takes another one out of its queue. Their buffers never come back, and in the end every esp_now_send()
    fails with ESP_ERR_ESPNOW_NO_MEM until the chip restarts. With one packet at a time its queue is empty then.

    No locking in here: results come from the Wi-Fi task, so MESPProtocol guards all calls with a mutex.
*/
class ESPSendQueue {
public:
    static const size_t MAX_LENGTH = 32;
    static const unsigned long LOST_MS = 500;     // a result that takes longer isn't coming any more
    static const unsigned long STUCK_MS = 2000;   // nothing but failures for this long: the Wi-Fi library is stuck

    struct Entry { NodeAddr addr; MPacket packet; };

    //! Queues a packet. Control and state packets replace an older one still waiting. False if the queue is full.
    bool push(const NodeAddr& addr, const MPacket& packet) {
        if(isEstop(packet)) {   // at once, and everything waiting afterwards
            for(auto it = queue_.begin(); it != queue_.end(); ++it) if(isEstop(it->packet) && same(*it, addr, packet)) { it->packet = packet; return true; }
            if(queue_.size() >= MAX_LENGTH) queue_.pop_back();
            queue_.push_front({addr, packet});
            return true;
        }
        if(packet.type == MPacket::PACKET_TYPE_CONTROL || packet.type == MPacket::PACKET_TYPE_STATE)
            for(auto& e: queue_) if(!isEstop(e.packet) && same(e, addr, packet)) { e.packet = packet; return true; }
        if(queue_.size() >= MAX_LENGTH) return false;
        queue_.push_back({addr, packet});
        return true;
    }

    //! The packet to send now, if any. Afterwards either finished() or failed() must follow.
    bool next(Entry& e, unsigned long now) {
        if(busy_) {
            if(now - sentMS_ < LOST_MS) return false;
            lost_++;
            failed(now);
        }
        if(queue_.empty()) return false;
        e = queue_.front();
        queue_.pop_front();
        busy_ = true;
        sentMS_ = now;
        return true;
    }

    //! The result of the last packet is there, whether it arrived or not
    void finished() { busy_ = false; failures_ = 0; }
    //! The last packet could not be handed over, or its result never came
    void failed(unsigned long now) { busy_ = false; if(failures_++ == 0) failingSinceMS_ = now; }

    bool stuck(unsigned long now) const { return failures_ >= 3 && now - failingSinceMS_ >= STUCK_MS; }
    bool idle() const { return !busy_ && queue_.empty(); }
    unsigned lost() const { return lost_; }
    void clear() { queue_.clear(); busy_ = false; failures_ = 0; }

private:
    static bool isEstop(const MPacket& p) { return p.type == MPacket::PACKET_TYPE_CONTROL && p.payload.control.estop; }
    static bool same(const Entry& e, const NodeAddr& addr, const MPacket& p) {
        return e.addr == addr && e.packet.type == p.type && e.packet.source == p.source && e.packet.extended == p.extended &&
               (p.type != MPacket::PACKET_TYPE_STATE || !p.extended || e.packet.payload.telemetry.part == p.payload.telemetry.part);
    }

    std::deque<Entry> queue_;
    bool busy_ = false;
    unsigned long sentMS_ = 0, failingSinceMS_ = 0;
    unsigned failures_ = 0, lost_ = 0;   // failures_: in a row
};

}; // rmt
}; // bb

#endif // BBRESPSENDQUEUE_H
