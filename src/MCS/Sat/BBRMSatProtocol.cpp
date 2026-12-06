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
    if(!wireFormatOK()) return false; // see BBRMPacket.h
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
        if(reader_.lastWasOutside()) {
            if(otherTextCB_ != nullptr) otherTextCB_(c);
            if(c == '\n' || c == '\r') {
                if(text_ == "~radiokey ok") radioKeyAck_ = true;
                if(text_.compare(0, 6, "~addr ") == 0) {
                    NodeAddr a;
                    std::string rest = text_.substr(6);
                    size_t sp = rest.find(' ');
                    if(sp != std::string::npos) { bridgeRadio_ = ProtocolType(rest[sp + 1]); rest = rest.substr(0, sp); }
                    a.fromString(rest);
                    if(!a.isZero() && a != bridgeAddr_) {
                        bridgeAddr_ = a;
                        bb::rmt::printf("Sat: the bridge's radio address is %s\n", a.toString().c_str());
                    }
                }
                text_.clear();
            } else if(text_.size() < 64) text_ += c;
        }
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
    if(failsafeMissing()) return false;
    // Note: no early return when no data is available -- MProtocol::step() must always run,
    // otherwise the comm timeout watchdog never fires when the link goes silent.
    NodeAddr addr;
    MPacket packet;
    for(int i=0; i<32 && receiveOne(addr, packet); i++) incomingPacket(addr, packet);
    // at once on the first step (the bridge forgets an earlier run's keys and tells its address), then every 5 s
    if(!keysCleared_ || (!linkKeys_.empty() && millis() - lastKeysMs_ > 5000)) sendKeys(true);
    return MProtocol::step();
}

void MSatProtocol::linkKeysChanged() { sendKeys(false); }

void MSatProtocol::overrideRadioKey(bool active, const PairingKey& key) {
    if(ser_ == nullptr) return;
    std::string line = std::string("~radiokey ") + (!active ? "-" : key.valid ? key.toHex() : "none") + "\n";
    radioKeyAck_ = false;
    ser_->write((const uint8_t*)line.data(), line.size());
    // wait for the bridge (an XBee takes about a second to settle after changing its key); packets meanwhile are handled
    NodeAddr a;
    MPacket p;
    unsigned long start = millis();
    while(!radioKeyAck_ && millis() - start < 4000) {
        if(receiveOne(a, p)) incomingPacket(a, p);
        else delay(5);
    }
    if(!radioKeyAck_) bb::rmt::printf("Sat: the bridge didn't confirm the radio key\n");
}

bool MSatProtocol::discoverNodes(float timeout) {
    PairingKey key = nextKey_.valid ? nextKey_ : ownKey_;
    if(bridgeRadio_ != MONACO_XBEE || !key.valid) return MProtocol::discoverNodes(timeout);
    foundEncrypted_.clear();
    overrideRadioKey(true);                   // unencrypted: droids nobody has paired yet
    bool res = MProtocol::discoverNodes(timeout / 2);
    std::vector<NodeDescription> plain = discoveredNodes_;
    overrideRadioKey(true, key);              // with our key: droids built with our password, paired already
    MProtocol::discoverNodes(timeout / 2);
    for(auto& n: discoveredNodes_) foundEncrypted_.insert(n.addr);
    for(auto& p: plain) {
        bool have = false;
        for(auto& n: discoveredNodes_) if(n.addr == p.addr) have = true;
        if(!have) discoveredNodes_.push_back(p);
    }
    overrideRadioKey(false);
    return res;
}

bool MSatProtocol::pairWith(const NodeDescription& descr) {
    PairingKey key = nextKey_.valid ? nextKey_ : ownKey_;
    if(bridgeRadio_ != MONACO_XBEE) return MProtocol::pairWith(descr);
    bool encrypted = key.valid && (foundEncrypted_.count(descr.addr) != 0 || isPaired(descr.addr));
    overrideRadioKey(true, encrypted ? key : PairingKey());
    bool ok = MProtocol::pairWith(descr);
    sendKeys(true);                           // the link key, before the bridge goes back to it
    overrideRadioKey(false);
    return ok;
}

bool MSatProtocol::isOwnAddressSuffix(const uint8_t suffix[3]) {
    if(bridgeAddr_.isZero()) return true;
    uint8_t s[3];
    addressSuffix(bridgeAddr_, s);
    return memcmp(s, suffix, 3) == 0;
}

void MSatProtocol::sendKeys(bool all) {
    lastKeysMs_ = millis();
    if(ser_ == nullptr) return;
    auto send = [this](const NodeAddr& a, const std::string& hex) {
        std::string line = "~key " + a.toString() + " " + hex + "\n";
        ser_->write((const uint8_t*)line.data(), line.size());
    };
    if(!keysCleared_) {
        static const char clear[] = "~key * -\n";
        ser_->write((const uint8_t*)clear, sizeof clear - 1);
        keysCleared_ = true;
    }
    for(auto& k: linkKeys_) {
        auto it = sentKeys_.find(k.first);
        if(all || it == sentKeys_.end() || it->second != k.second) send(k.first, k.second.toHex());
    }
    for(auto& k: sentKeys_) if(linkKeys_.count(k.first) == 0) send(k.first, "-");
    sentKeys_ = linkKeys_;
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

bool MSatProtocol::startRemoteBridge(Stream* serial, const std::string& command, float timeoutSeconds,
                                     std::function<void(const std::string&)> log) {
    if(serial == nullptr) return false;
    std::string line, cmd = command + "\r\n";
    unsigned long start = millis(), lastSent = 0;
    bool received = false;   // the remote took the command (echoed it, or is setting up the radio): don't repeat it
    while(millis() - start < (unsigned long)(timeoutSeconds * 1000)) {
        if(!received && (lastSent == 0 || millis() - lastSent > 1000)) {
            serial->write((const uint8_t*)cmd.data(), cmd.size());
            lastSent = millis();
        }
        while(serial->available()) {
            char c = serial->read();
            if(c != '\n' && c != '\r') { if(line.size() < 300) line += c; continue; }
            if(line.empty()) continue;
            if(log != nullptr) log(line);
            // Monaco Remotes: "Sat Bridge mode: ..." when it starts, "SatBridge: ..." every 5 s while it runs
            bool confirmed = line.find("Sat Bridge mode") != std::string::npos || line.find("SatBridge:") != std::string::npos;
            if(line.find("satbridge") != std::string::npos || line.find("Setting up") != std::string::npos) received = true;
            line.clear();
            if(confirmed) return true;
        }
        delay(10);
    }
    return false;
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
