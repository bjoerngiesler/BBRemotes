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
    if(failsafeMissing()) return false;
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
