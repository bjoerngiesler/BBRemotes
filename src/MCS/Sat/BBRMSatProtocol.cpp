#include "BBRMSatProtocol.h"

using namespace bb;
using namespace bb::rmt;

MSatProtocol::MSatProtocol(): ser_(nullptr) {
}

bool MSatProtocol::init(const std::string& nodeName) {
    Serial1.begin(DEFAULT_BAUD);
    return init(nodeName, &Serial1);
}

bool MSatProtocol::init(const std::string& nodeName, Stream* serial) {
    nodeName_ = nodeName;
    ser_ = serial;
    return ser_ != nullptr;
}

bool MSatProtocol::acceptsPairingRequests() {
    // Same policy as ESP-NOW: accept while no configurator is set up here, or once one is paired.
    bool isConfigurator = (configurator_ == nullptr);
    for(auto& n: pairedNodes_) {
        if(n.isConfigurator) isConfigurator = true;
    }
    return isConfigurator;
}

bool MSatProtocol::receiveOne(NodeAddr& addr, MPacket& packet) {
    if(ser_ == nullptr) return false;
    while(ser_->available()) {
        char c = ser_->read();
        bool complete = reader_.feed(c);
        if(reader_.lastWasOutside() && otherTextCB_ != nullptr) otherTextCB_(c);
        if(complete) {
            if(deserializeSatLine(reader_.line(), addr, packet)) {
                // A bridge forwards packets with their senders' addresses, never the broadcast address: this is our
                // own line coming back, i.e. the other end echoes (a console, not a bridge in bridge mode).
                if(addr == SAT_BROADCAST_ADDR) {
                    static unsigned long lastWarning = 0;
                    if(lastWarning == 0 || millis() - lastWarning > 5000) {
                        lastWarning = millis() | 1;
                        bb::rmt::printf("Sat: the other end sends our own packets back -- is it in bridge mode? (A console "
                                        "echoes what it gets.)\n");
                    }
                    continue;
                }
                return true;
            }
            bb::rmt::printf("Sat: ignoring invalid line\n");
        }
    }
    return false;
}

bool MSatProtocol::step() {
    // Note: no early return when no data is available -- MProtocol::step() must always run,
    // otherwise the comm timeout watchdog never fires when the link goes silent.
    NodeAddr addr;
    MPacket packet;
    for(int i=0; i<32 && receiveOne(addr, packet); i++) incomingPacket(addr, packet);
    return MProtocol::step();
}

bool MSatProtocol::transmitRaw(const NodeAddr& addr, const MPacket& packet) {
    if(ser_ == nullptr) return false;
    std::string line = serializeSatLine(addr, packet);
    ser_->write((const uint8_t*)line.data(), line.size());
    return true;
}

bool MSatProtocol::transmitRawBroadcast(const MPacket& packet) {
    return transmitRaw(SAT_BROADCAST_ADDR, packet);
}

void MSatProtocol::printInfo() {

}

bool MSatProtocol::waitForPacket(std::function<bool(const MPacket&, const NodeAddr& )> fn, 
                                 NodeAddr& addr, MPacket& packet, 
                                 bool handleOthers, float timeout) {
    unsigned long start = millis();
    while(true) {
        NodeAddr a;
        MPacket p;
        while(receiveOne(a, p)) {
            if(fn(p, a)) {
                addr = a;
                packet = p;
                return true;
            }
            if(handleOthers) incomingPacket(a, p);
        }
        if(millis() - start >= (unsigned long)(timeout * 1000)) return false;
        delay(1);
    }
}
