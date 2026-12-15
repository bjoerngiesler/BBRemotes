#include "BBRMSatProtocol.h"
#include <cstdlib>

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
                if(text_.compare(0, 9, "~channel ") == 0) {
                    // "~channel ok <n>" / "~channel failed <n>": the answer to setChannel(), with the radio's channel
                    bool ok = text_.compare(9, 3, "ok ") == 0;
                    size_t sp = text_.rfind(' ');
                    int ch = sp != std::string::npos ? atoi(text_.c_str() + sp + 1) : 0;
                    if(ch > 0 && ch < 256) bridgeChannel_ = uint8_t(ch);
                    channelReply_ = ok ? 1 : -1;
                }
                if(text_.compare(0, 10, "~spectrum ") == 0) {
                    // the answer to measureSpectrum(): the measurement, or "~spectrum failed"
                    spectrumReply_ = parseSpectrumLine(text_, spectrum_) ? 1 : -1;
                }
                if(text_.compare(0, 6, "~addr ") == 0) {
                    // "~addr <address> <type> [<channel>] [spectrum]"
                    NodeAddr a;
                    std::string rest = text_.substr(6);
                    size_t sp = rest.find(' ');
                    if(sp != std::string::npos) {
                        bridgeRadio_ = ProtocolType(rest[sp + 1]);
                        bridgeChannel_ = 0;
                        bridgeSpectrum_ = false;
                        // the words after the type: a number is the channel, "spectrum" says it can measure
                        size_t pos = rest.find(' ', sp + 1);
                        while(pos != std::string::npos) {
                            size_t end = rest.find(' ', pos + 1);
                            std::string word = rest.substr(pos + 1, end == std::string::npos ? std::string::npos : end - pos - 1);
                            if(word == "spectrum") bridgeSpectrum_ = true;
                            else if(!word.empty() && word[0] >= '0' && word[0] <= '9') {
                                int ch = atoi(word.c_str());
                                if(ch > 0 && ch < 256) bridgeChannel_ = uint8_t(ch);
                            }
                            pos = end;
                        }
                        if(bridgeChannel_ != 0 && storedChannel_ != 0 && storedChannel_ != bridgeChannel_) restoreChannel_ = true;
                        rest = rest.substr(0, sp);
                    }
                    a.fromString(rest);
                    if(!a.isZero() && a != bridgeAddr_) {
                        bridgeAddr_ = a;
                        bb::rmt::printf("Sat: the bridge's radio address is %s\n", a.toString().c_str());
                    }
                }
                text_.clear();
            } else if(text_.size() < 320) text_ += c;   // a "~spectrum" answer is up to about 230 characters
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
    if(restoreChannel_) {
        restoreChannel_ = false;
        if(!setChannel(storedChannel_)) bb::rmt::printf("Sat: could not switch the bridge to the stored channel %d\n", storedChannel_);
        else bb::rmt::printf("Sat: bridge on the stored channel %d\n", storedChannel_);
    }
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

std::vector<uint8_t> MSatProtocol::availableChannels() {
    std::vector<uint8_t> c;
    if(bridgeChannel_ == 0) return c;
    if(bridgeRadio_ == MONACO_ESPNOW) for(uint8_t i = 1; i <= 13; i++) c.push_back(i);
    else if(bridgeRadio_ == MONACO_XBEE) for(uint8_t i = 11; i <= 26; i++) c.push_back(i);   // the bridge refuses those its XBee lacks
    else c.push_back(bridgeChannel_);
    return c;
}

bool MSatProtocol::setChannel(uint8_t channel) {
    if(ser_ == nullptr || bridgeChannel_ == 0) return false;
    if(channel == bridgeChannel_) return true;
    std::string line = "~channel " + std::to_string(channel) + "\n";
    channelReply_ = 0;
    ser_->write((const uint8_t*)line.data(), line.size());
    // the answer comes within a few ms; packets meanwhile are handled
    NodeAddr a;
    MPacket p;
    unsigned long start = millis();
    while(channelReply_ == 0 && millis() - start < 1000) {
        if(receiveOne(a, p)) incomingPacket(a, p);
        else delay(1);
    }
    if(channelReply_ == 0) bb::rmt::printf("Sat: the bridge didn't answer the channel change to %d\n", channel);
    return channelReply_ == 1 && bridgeChannel_ == channel;
}

bool MSatProtocol::measureSpectrum(SpectrumMeasurement& result) {
    if(ser_ == nullptr || !bridgeSpectrum_) return false;
    static const char cmd[] = "~spectrum\n";
    spectrumReply_ = 0;
    ser_->write((const uint8_t*)cmd, sizeof cmd - 1);
    // ESP-NOW takes about 1.3 s, an XBee about 1 s (its own timeout is 3 s); packets meanwhile are handled
    NodeAddr a;
    MPacket p;
    unsigned long start = millis();
    while(spectrumReply_ == 0 && millis() - start < 5000) {
        if(receiveOne(a, p)) incomingPacket(a, p);
        else delay(5);
    }
    if(spectrumReply_ == 0) bb::rmt::printf("Sat: the bridge didn't answer the spectrum measurement\n");
    if(spectrumReply_ != 1) return false;
    result = spectrum_;
    if(bridgeChannel_ != 0 && result.currentChannel != 0) bridgeChannel_ = result.currentChannel;   // (0: it can't change)
    return true;
}

// Why the bridge can't measure channels, by the radio it reported
std::string MSatProtocol::channelInfo() {
    if(supportsSpectrumMeasurement()) return "";
    switch(bridgeRadio_) {
    case INVALID_PROTOCOL: return "Waiting for the bridge";
    case MONACO_BLE: return "Not available for Bluetooth LE";
    case MONACO_UDP: return "Not available for UDP";
    case MONACO_ESPNOW: if(!supportsChannelChange()) return "Not available: follows the bridge's Wi-Fi"; break;
    case MONACO_XBEE: if(!supportsChannelChange()) return "Not available: XBee not in API mode"; break;
    default: break;
    }
    return "Not available: update the bridge (1.1.1+)";
}

bool MSatProtocol::discoverNodes(float timeout) {
    if(timeout <= 0) timeout = 5;   // 0: this protocol's usual search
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
