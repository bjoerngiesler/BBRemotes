#include "BBRSatBridge.h"

using namespace bb;
using namespace bb::rmt;

bool SatBridge::begin() {
    if(radio_ == nullptr || serial_ == nullptr) return false;
    radio_->setForwardMode([this](const NodeAddr& addr, const MPacket& packet) {
        std::string line = serializeSatLine(addr, packet);
        serial_->write((const uint8_t*)line.data(), line.size());
        toSerial_++;
    });
    running_ = true;
    return true;
}

void SatBridge::end() {
    if(!running_) return;
    if(radio_ != nullptr) radio_->setForwardMode(nullptr);
    running_ = false;
}

void SatBridge::step() {
    if(!running_) return;
    radio_->step(); // receives, and forwards everything through the callback set in begin()

    // Bounded, so a flood on the serial line can't starve the radio.
    for(int n=0; n<512 && serial_->available(); n++) {
        if(!reader_.feed(char(serial_->read()))) continue;
        NodeAddr addr;
        MPacket packet;
        if(!deserializeSatLine(reader_.line(), addr, packet)) { invalid_++; continue; }
        bool ok = (addr == SAT_BROADCAST_ADDR) ? radio_->transmitRawBroadcast(packet) : radio_->transmitRaw(addr, packet);
        if(ok) toRadio_++; else sendFailures_++;
    }
}
