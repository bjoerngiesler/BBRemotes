// A simulated XBee on a HardwareSerial, for testing MXBProtocol: text mode ("+++" with its guard times and its 10 s
// timeout), API mode 2, saved and unsaved settings, garbled bytes at the wrong baud rate, and a node on the radio that
// keeps sending. Real time, in its own thread.
#pragma once
#include <Arduino.h>
#include <MCS/BBRMPacket.h>
#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <vector>

class XBeeSim {
public:
    typedef std::map<std::string, std::vector<uint8_t>> Settings;
    HardwareSerial host;                    // the board's port
    std::atomic<unsigned> packetsSent{0};   // radio packets sent by the board
    std::atomic<unsigned> controlSent{0};   // of these, control packets
    std::atomic<unsigned> otherUnicasts{0}; // ... and others to a single node
    std::atomic<unsigned> controlAcked{0};  // control packets sent with a request for an acknowledgement
    std::atomic<bool> absent{false};        // the receivers are switched off: 76 ms per packet that wants an ACK, else 12
    std::atomic<unsigned> estopUnacked{0};  // E-stops sent without
    std::atomic<unsigned long> estopMS{0};  // when the first E-stop went out
    std::atomic<unsigned> saves{0};         // WR
    std::atomic<unsigned> plusses{0};       // times text mode was entered
    std::atomic<unsigned> channelDelay{0};  // ms until CH is answered, as when it still has packets to send
    std::atomic<unsigned> loseChannel{0};   // so many CH commands get lost
    std::atomic<unsigned> channel{0};       // the last CH
    std::atomic<unsigned> channelsVisited{0};   // bit 0: channel 11
    std::atomic<unsigned> radioChannel{0};  // the sending node's channel, 0: heard on all

    //! bd: 3 = 9600 (factory default), 8 = 230400. ap: 0 transparent (factory default), 2 = API mode
    XBeeSim(uint8_t bd, uint8_t ap, const std::vector<uint8_t>& radioPacket = {}, uint16_t scanMask = 0x1ffe): radioPacket_(radioPacket) {
        saved_ = { {"BD", {bd}}, {"AP", {ap}}, {"SH", {0, 0x13, 0xa2, 0}}, {"SL", {0x42, 0x3e, 0x4b, 0x84}}, {"VR", {0x20, 0x0d}},
                   {"CH", {0x0c}}, {"ID", {0x33, 0x32}}, {"MY", {0, 0}}, {"MM", {0}}, {"RR", {0}}, {"EE", {0}}, {"SC", {uint8_t(scanMask >> 8), uint8_t(scanMask)}},
                   {"NI", {' '}}, {"CT", {0x64}}, {"NT", {0x19}}, {"PP", {8}}, {"ED", {0x5c}} };
        host.setRxBufferSize(256);
        host.connect(&port_);
        powerUp();
    }
    ~XBeeSim() { powerDown(); }
    void powerDown() { if(thread_.joinable()) { stop_ = true; thread_.join(); } }
    void powerUp() { powerDown(); active_ = saved_; text_ = false; line_.clear(); plus_ = 0; frame_.clear(); inFrame_ = esc_ = false;
                     lastRX_ = millis(); stop_ = false; thread_ = std::thread([this]() { run(); }); }
    //! Only while powered down
    const Settings& saved() const { return saved_; }
    const Settings& active() const { return active_; }

private:
    static unsigned long bps(uint8_t bd) { static const unsigned long r[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400}; return r[bd]; }
    void out(const std::vector<uint8_t>& d) {
        bool match = host.baud() == bps(active_["BD"][0]);
        for(uint8_t b: d) port_.write(match ? b : uint8_t(b * 37 + 0x55));
    }
    void text(const std::string& s) { out(std::vector<uint8_t>(s.begin(), s.end())); }
    void sendFrame(const std::vector<uint8_t>& d) {
        std::vector<uint8_t> o = {0x7e};
        auto put = [&o](uint8_t b) { if(b == 0x7e || b == 0x7d || b == 0x11 || b == 0x13) { o.push_back(0x7d); b ^= 0x20; } o.push_back(b); };
        uint8_t sum = 0;
        put(uint8_t(d.size() >> 8)); put(uint8_t(d.size()));
        for(uint8_t b: d) { put(b); sum += b; }
        put(0xff - sum);
        out(o);
    }
    void run() {
        while(!stop_) {
            while(port_.available()) {
                uint8_t b = port_.read();
                if(host.baud() != bps(active_["BD"][0])) b = uint8_t(b * 37 + 0x55);
                received(b);
            }
            unsigned long now = millis();
            if(!text_ && plus_ == 3 && now - lastRX_ >= 1000) { text_ = true; pending_ = active_; lastText_ = now; plusses++; text("OK\r"); plus_ = 0; }
            if(text_ && now - lastText_ >= 10000) { text_ = false; line_.clear(); }
            if(!radioPacket_.empty() && now - lastRadio_ >= 40) {
                lastRadio_ = now;
                if(!text_ && (radioChannel == 0 || radioChannel == active_["CH"][0])) {
                    std::vector<uint8_t> f = {0x80, 0, 0x13, 0xa2, 0, 0x41, 0xfe, 0xe6, 0xac, 40, 0};
                    f.insert(f.end(), radioPacket_.begin(), radioPacket_.end());
                    if(active_["AP"][0] == 2) sendFrame(f); else out(radioPacket_);
                }
            }
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    }
    void received(uint8_t b) {
        unsigned long now = millis();
        if(text_) {
            lastText_ = now;
            if(b != '\r') line_ += char(b); else { textCommand(line_); line_.clear(); }
        } else {
            if(b == '+' && (plus_ > 0 || now - lastRX_ >= 1000) && plus_ < 3) plus_++; else plus_ = 0;
            if(active_["AP"][0] == 2) frameByte(b);
        }
        lastRX_ = now;
    }
    void textCommand(const std::string& l) {
        if(l == "AT") { text("OK\r"); return; }
        if(l == "ATCN") { text("OK\r"); active_ = pending_; text_ = false; return; }
        if(l == "ATWR") { saved_ = pending_; saves++; text("OK\r"); return; }
        std::string c = l.size() >= 4 ? l.substr(2, 2) : "";
        if(l.compare(0, 2, "AT") != 0 || pending_.count(c) == 0) { text("ERROR\r"); return; }
        std::string arg = l.substr(4);
        if(!arg.empty() && arg[0] == '=') arg = arg.substr(1);
        std::vector<uint8_t>& v = pending_[c];
        if(arg.empty()) { std::string h; char t[4]; for(uint8_t x: v) { snprintf(t, sizeof t, "%02X", x); h += t; } text(h + "\r"); return; }
        if(c == "NI") v.assign(arg.begin(), arg.end());
        else { unsigned long n = strtoul(arg.c_str(), nullptr, 16); v = n > 0xff ? std::vector<uint8_t>{uint8_t(n >> 8), uint8_t(n)} : std::vector<uint8_t>{uint8_t(n)}; }
        text("OK\r");
    }
    void frameByte(uint8_t b) {
        if(b == 0x7e) { inFrame_ = true; esc_ = false; frame_.clear(); return; }
        if(!inFrame_) return;
        if(b == 0x7d) { esc_ = true; return; }
        if(esc_) { b ^= 0x20; esc_ = false; }
        frame_.push_back(b);
        size_t len = frame_.size() < 2 ? 0xffff : size_t(frame_[0] << 8 | frame_[1]);
        if(frame_.size() < len + 3) return;
        inFrame_ = false;
        uint8_t sum = 0;
        for(size_t i=2; i<frame_.size(); i++) sum += frame_[i];
        if(sum != 0xff || len == 0) return;
        std::vector<uint8_t> d(frame_.begin() + 2, frame_.end() - 1);
        if(d[0] == 0x00) { packetsSent++;
            bb::rmt::MPacket p;
            if(d.size() != 11 + sizeof(p)) return;
            memcpy(&p, d.data() + 11, sizeof(p));
            bool ack = d[10] == 0;
            if(p.type == bb::rmt::MPacket::PACKET_TYPE_CONTROL) {
                controlSent++;
                if(ack) controlAcked++;
                if(p.payload.control.estop && estopMS == 0) estopMS = millis();
                if(p.payload.control.estop && !ack) estopUnacked++;
            }
            else if(d[8] != 0xff || d[9] != 0xff) otherUnicasts++;
            if(absent) std::this_thread::sleep_for(std::chrono::milliseconds(ack ? 75 : 10));   // sleeping takes 1-3 ms longer
            if(d[1] != 0) sendFrame({0x89, d[1], uint8_t(absent && ack ? 1 : 0)});
            return;
        }
        if(d[0] != 0x08 || d.size() < 4) return;
        std::string c(d.begin() + 2, d.begin() + 4);
        std::vector<uint8_t> r = {0x88, d[1], d[2], d[3], 0};
        if(c == "WR") { saved_ = active_; saves++; }
        else if(active_.count(c) == 0) r[4] = 2;
        else if(d.size() > 4) {
            if(c == "CH") {
                if(loseChannel > 0) { loseChannel--; return; }
                std::this_thread::sleep_for(std::chrono::milliseconds(channelDelay));
                channel = d[4];
                channelsVisited |= 1u << (d[4] - 11);
            }
            active_[c].assign(d.begin() + 4, d.end());
        }
        else r.insert(r.end(), active_[c].begin(), active_[c].end());
        sendFrame(r);
    }

    HardwareSerial port_;
    Settings saved_, active_, pending_;
    std::vector<uint8_t> radioPacket_, frame_;
    bool text_ = false, inFrame_ = false, esc_ = false;
    int plus_ = 0;
    std::string line_;
    unsigned long lastRX_ = 0, lastText_ = 0, lastRadio_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};
