#include "BBRSatBridge.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

using namespace bb;
using namespace bb::rmt;

bool SatBridge::begin() {
    if(radio_ == nullptr || serial_ == nullptr) return false;
    radio_->setForwardMode([this](const NodeAddr& addr, const MPacket& packet) {
        std::string line = serializeSatLine(addr, packet);
        unsigned long t = micros();
        if(lastFromRadio_ != 0 && t - lastFromRadio_ > maxFromRadioGap_) maxFromRadioGap_ = t - lastFromRadio_;
        lastFromRadio_ = t;
        serial_->write((const uint8_t*)line.data(), line.size());
        t = micros() - t;
        if(t > maxWrite_) maxWrite_ = t;
        toSerial_++;
    });
    lastReport_ = millis();
    lastStepEnd_ = 0;
    running_ = true;
    return true;
}

void SatBridge::end() {
    if(!running_) return;
    if(radio_ != nullptr) {
        for(auto& a: keyed_) radio_->setForwardKey(a, PairingKey());
        radio_->overrideRadioKey(false);
        radio_->setForwardMode(nullptr);
    }
    keyed_.clear();
    running_ = false;
}

bool SatBridge::handleKeyLine(const std::string& line) {
    // "~radiokey <32 hex digits | none | ->": see MProtocol::overrideRadioKey() (none: unencrypted, -: end)
    if(line.compare(0, 10, "~radiokey ") == 0) {
        std::string arg = line.substr(10);
        if(arg == "-") radio_->overrideRadioKey(false);
        else radio_->overrideRadioKey(true, PairingKey::fromHex(arg));   // "none": invalid, i.e. unencrypted
        serial_->write((const uint8_t*)"~radiokey ok\n", 13);
        return true;
    }
    // "~channel <n>": switch the radio (the host searches all channels, and follows a droid to its own).
    // Answer "~channel ok <n>", or "~channel failed <current>" if the radio can't.
    if(line.compare(0, 9, "~channel ") == 0) {
        int ch = atoi(line.c_str() + 9);
        bool ok = ch > 0 && ch < 256 && radio_->supportsChannelChange() && radio_->setChannel(uint8_t(ch));
        char reply[40];
        snprintf(reply, sizeof reply, "~channel %s %u\n", ok ? "ok" : "failed", (unsigned)radio_->currentChannel());
        serial_->write((const uint8_t*)reply, strlen(reply));
        return true;
    }
    // "~spectrum": measure how busy each channel is (Protocol::measureSpectrum(); the radio leaves its channel for
    // about a second, packets meanwhile are lost). Answer with serializeSpectrumLine(), or "~spectrum failed".
    if(line == "~spectrum") {
        SpectrumMeasurement m;
        std::string reply = radio_->supportsSpectrumMeasurement() && radio_->measureSpectrum(m) ? serializeSpectrumLine(m)
                                                                                                 : std::string("~spectrum failed");
        reply += "\n";
        serial_->write((const uint8_t*)reply.data(), reply.size());
        return true;
    }
    if(line.compare(0, 5, "~key ") != 0) return false;
    size_t sp = line.find(' ', 5);
    if(sp == std::string::npos) return true;
    if(line.compare(5, sp - 5, "*") == 0) {   // "~key * -": the other end (re)started, forget all
        for(auto& a: keyed_) radio_->setForwardKey(a, PairingKey());
        keyed_.clear();
        // and tell it our radio address: it's the other end's address for its peers (pairing packets name it)
        NodeAddr own = radio_->radioAddress();
        if(!own.isZero()) {
            // and its channel, if it can change it (older bridges don't send one: no "~channel" then)
            std::string reply = "~addr " + own.toString() + " " + char(radio_->protocolType());
            if(radio_->supportsChannelChange()) reply += " " + std::to_string(radio_->currentChannel());
            // and that it answers "~spectrum" (bridges before 1.1.1 don't say so, and don't)
            if(radio_->supportsSpectrumMeasurement()) reply += " spectrum";
            reply += "\n";
            serial_->write((const uint8_t*)reply.data(), reply.size());
        }
        return true;
    }
    NodeAddr addr;
    addr.fromString(line.substr(5, sp - 5));
    if(addr.isZero()) return true;
    PairingKey key = PairingKey::fromHex(line.substr(sp + 1));   // "-": invalid, removes it
    auto it = keyed_.find(addr);
    if(key.valid || it != keyed_.end()) radio_->setForwardKey(addr, key);
    if(key.valid) keyed_.insert(addr);
    else if(it != keyed_.end()) keyed_.erase(it);
    return true;
}

void SatBridge::step() {
    if(!running_) return;
    unsigned long start = micros();
    if(lastStepEnd_ != 0 && start - lastStepEnd_ > maxGap_) maxGap_ = start - lastStepEnd_;
    radio_->step(); // receives, and forwards everything through the callback set in begin()
    unsigned long t = micros() - start;
    if(t > maxRadio_) maxRadio_ = t;

    // Bounded, so a flood on the serial line can't starve the radio.
    for(int n=0; n<512 && serial_->available(); n++) {
        char c = char(serial_->read());
        bool complete = reader_.feed(c);
        if(reader_.lastWasOutside()) { // text between packets: collect it into lines for the callback
            if(c == '\n' || c == '\r') {
                std::string line;
                line.swap(text_);
                if(handleKeyLine(line)) continue;
                if(!line.empty() && textLineCB_ != nullptr) {
                    textLineCB_(line);
                    if(!running_) return; // the callback ended the bridge (e.g. to switch radios)
                }
            } else if(text_.size() < 200) {
                text_ += c;
            }
        }
        if(!complete) continue;
        NodeAddr addr;
        MPacket packet;
        if(!deserializeSatLine(reader_.line(), addr, packet)) { invalid_++; continue; }
        unsigned long ts = micros();
        if(lastFromSerial_ != 0 && ts - lastFromSerial_ > maxFromSerialGap_) maxFromSerialGap_ = ts - lastFromSerial_;
        lastFromSerial_ = ts;
        bool ok = (addr == SAT_BROADCAST_ADDR) ? radio_->transmitRawBroadcast(packet) : radio_->transmitRaw(addr, packet);
        ts = micros() - ts;
        if(ts > maxSend_) maxSend_ = ts;
        if(ok) toRadio_++; else sendFailures_++;
    }
    lastStepEnd_ = micros();
    if(lastStepEnd_ - start > maxStep_) maxStep_ = lastStepEnd_ - start;
    if(reportMs_ != 0 && millis() - lastReport_ >= reportMs_) timingReport();
}

void SatBridge::timingReport() {
    char line[240];
    snprintf(line, sizeof(line), "SatBridge timing, max ms in %lus: step %.1f, radio %.1f, serial write %.1f, radio send %.1f, between steps %.1f; "
             "gaps between packets from radio %.0f, from serial %.0f\n",
             reportMs_ / 1000, maxStep_ / 1000.0, maxRadio_ / 1000.0, maxWrite_ / 1000.0, maxSend_ / 1000.0, maxGap_ / 1000.0,
             maxFromRadioGap_ / 1000.0, maxFromSerialGap_ / 1000.0);
    serial_->write((const uint8_t*)line, strlen(line));
    lastReport_ = millis();
    maxStep_ = maxRadio_ = maxWrite_ = maxSend_ = maxGap_ = maxFromRadioGap_ = maxFromSerialGap_ = 0;
    lastStepEnd_ = micros();   // the report's own write doesn't count as a gap
}
