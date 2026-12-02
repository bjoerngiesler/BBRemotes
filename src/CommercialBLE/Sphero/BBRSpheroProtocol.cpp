#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRSpheroProtocol.h"
#include "BBRSpheroTransmitter.h"

using namespace bb;
using namespace bb::rmt;

static const char* INITIAL_SVC_UUID = "00020001-574f-4f20-5370-6865726f2121";
static const char* INITIAL_CHR_UUID = "00020005-574f-4f20-5370-6865726f2121";
static const char* CONTROL_SVC_UUID = "00010001-574f-4f20-5370-6865726f2121";
static const char* CONTROL_CHR_UUID = "00010002-574f-4f20-5370-6865726f2121";

static const uint8_t ESC = 0xAB;
static const uint8_t SOP = 0x8D;
static const uint8_t EOP = 0xD8;
static const uint8_t ESC_ESC = 0x23;
static const uint8_t ESC_SOP = 0x05;
static const uint8_t ESC_EOP = 0x50;

static std::vector<std::string> inputNames_ = {INPUT_NAME_SPEED, INPUT_NAME_TURN_ANGLE, INPUT_NAME_TURN_RATE, INPUT_NAME_DOME_ANGLE, INPUT_NAME_DOME_RATE, 
                                               INPUT_NAME_EMOTE_0, INPUT_NAME_EMOTE_1, INPUT_NAME_EMOTE_2, INPUT_NAME_EMOTE_3, INPUT_NAME_EMOTE_4};

SpheroProtocol::SpheroProtocol() {
    seqnum_ = 0;
    initialChar_ = -1;
    controlChar_ = -1;
}

uint8_t SpheroProtocol::numTransmitterTypes() { return 1; }

Transmitter* SpheroProtocol::createTransmitter(uint8_t transmitterType) {
    if(transmitter_ == nullptr) transmitter_ = new SpheroTransmitter(this);
    return transmitter_;
}

bool SpheroProtocol::isAcceptableForDiscovery(const std::string& name) {
    return name.rfind("D2-", 0) == 0;   // Sphero's R2-D2 ("D2-xxxx")
}

bool SpheroProtocol::syncInputs(const NodeDescription& descr) {
    inputs_[descr.addr] = inputNames_;
    return true;
}

static const std::string EMPTY("");

uint8_t SpheroProtocol::numInputs(const NodeAddr& addr) {
    return inputNames_.size();
}

const std::string& SpheroProtocol::inputName(const NodeAddr& addr, InputID input) {
    if(input < inputNames_.size()) return inputNames_[input];
    return EMPTY;
}

InputID SpheroProtocol::inputWithName(const NodeAddr& addr, const std::string& name) {
    for(unsigned int i=0; i<inputNames_.size(); i++) if(inputNames_[i] == name) return i;
    return INPUT_INVALID;
}

static const SpheroProtocol::Command CMD_WAKEUP = {0x0a, 0x13, 0x0d}; // no args
static const SpheroProtocol::Command CMD_SLEEP  = {0x0a, 0x13, 0x01}; // no args

bool SpheroProtocol::setAwake(bool awake) {
    return transmitCommand(awake ? CMD_WAKEUP : CMD_SLEEP, nullptr, 0);
}


bool SpheroProtocol::pairWith(const NodeDescription& descr) {
    if(isPaired(descr.addr)) {
        Serial.printf("Already paired with %s\n", descr.addr.toString().c_str());
        return false;
    }

    if(connect(descr.addr) == false) {
        Serial.printf("Could not connect\n");
        return false;
    }

    mixManagers_[descr.addr] = MixManager();
    if(Protocol::pairWith(descr) == false) return false;

    // Sphero mixes live on our side, like Droid Depot's. Give a freshly paired droid the default mixes.
    MixManager& mgr = mixManager(descr.addr);
    if(mgr.numMixes() == 0) SpheroTransmitter::setDefaultMixes(mgr);
    return true;
}


bool SpheroProtocol::connect(const NodeAddr& addr) {
    initialChar_ = controlChar_ = -1;
    if(!connectDevice(addr)) return false;
    initialChar_ = central_->characteristic(INITIAL_SVC_UUID, INITIAL_CHR_UUID);
    controlChar_ = central_->characteristic(CONTROL_SVC_UUID, CONTROL_CHR_UUID);
    if(initialChar_ < 0 || controlChar_ < 0) {
        Serial.printf("Failed to find the %s characteristic\n", initialChar_ < 0 ? "initial" : "control");
        central_->disconnect();
        initialChar_ = controlChar_ = -1;
        return false;
    }
    Serial.printf(" - Found the characteristics\n");

    Serial.printf(" - Doing initial writes... ");
    initialWrites();
    Serial.printf("done.\n");

    Serial.printf(" - Waking up from sleep... ");
    setAwake(true); // was sleep(false), which called the POSIX sleep() instead
    Serial.printf("done.\n");

    return true;
}

bool SpheroProtocol::initialWrites() {
    if(initialChar_ < 0) {
        Serial.printf("No initial characteristic\n");
        return false;
    }

    const char *initial = "usetheforce...band";
    return central_->write(initialChar_, (const uint8_t*)initial, strlen(initial));
}

bool SpheroProtocol::transmitCommand(const Command& cmd, uint8_t *payload, uint8_t len) {
    if(controlChar_ < 0 || central_ == nullptr) return false;
    uint8_t buf[128], escapedBuf[2*128+3];
    unsigned int i=0, j=0;
    if(len > sizeof(buf) - 6) return false;

    // flags, [target ID], device ID, command ID, sequence number, payload
    buf[i++] = cmd.byte1;
    if(cmd.byte1 & 0x10) buf[i++] = cmd.target;
    buf[i++] = cmd.byte2;
    buf[i++] = cmd.byte3;
    buf[i++] = seqnum_++;
    for(int ii=0; ii<len; ii++) buf[i++] = payload[ii];

    // The checksum is over the unescaped bytes, and is escaped like them
    uint8_t checksum = 0;
    for(unsigned int ii=0; ii<i; ii++) checksum += buf[ii];
    buf[i++] = checksum ^ 0xff;

    escapedBuf[j++] = SOP;
    for(unsigned int ii=0; ii<i; ii++) {
        switch(buf[ii]) {
        case ESC: escapedBuf[j++] = ESC; escapedBuf[j++] = ESC_ESC; break;
        case SOP: escapedBuf[j++] = ESC; escapedBuf[j++] = ESC_SOP; break;
        case EOP: escapedBuf[j++] = ESC; escapedBuf[j++] = ESC_EOP; break;
        default:  escapedBuf[j++] = buf[ii]; break;
        }
    }
    escapedBuf[j++] = EOP;

    // Serial.printf("Sending %d bytes: ", j);
    // for(unsigned int ii=0; ii<j; ii++) Serial.printf("0x%02x ", escapedBuf[ii]);
    // Serial.printf("\n");

    return central_->write(controlChar_, escapedBuf, j);
}

#endif // BBR_HAS_COMMERCIAL_BLE