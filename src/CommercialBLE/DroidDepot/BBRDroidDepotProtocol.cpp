#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRDroidDepotProtocol.h"
#include "BBRDroidDepotTransmitter.h"

using namespace bb;
using namespace bb::rmt;

static const char* SERVICE_UUID = "09b600a0-3e42-41fc-b474-e9c0c8f0c801";
static const char* WRITE_UUID = "09b600b1-3e42-41fc-b474-e9c0c8f0c801";   // (notifications: 09b600b0-..., unused)

const std::vector<std::string> DroidDepotProtocol::inputNames = {
    INPUT_NAME_SPEED, 
    INPUT_NAME_TURN_RATE, 
    INPUT_NAME_DOME_RATE, 
    INPUT_NAME_EMOTE_0, 
    INPUT_NAME_EMOTE_1, 
    INPUT_NAME_EMOTE_2, 
    "Accessory"
};

static const std::string EMPTY("");

DroidDepotProtocol::DroidDepotProtocol() {
    writeChar_ = -1;
}

uint8_t DroidDepotProtocol::numTransmitterTypes() { return 1; }

Transmitter* DroidDepotProtocol::createTransmitter(uint8_t transmitterType) {
    if(transmitter_ == nullptr) {
        transmitter_ = new DroidDepotTransmitter(this);
    }
    return transmitter_;
}

bool DroidDepotProtocol::isAcceptableForDiscovery(const std::string& name) {
    return name == "DROID";
}

bool DroidDepotProtocol::connect(const NodeAddr& addr) {
    writeChar_ = -1;
    if(!connectDevice(addr)) return false;
    writeChar_ = central_->characteristic(SERVICE_UUID, WRITE_UUID);
    if(writeChar_ < 0) {
        Serial.printf("Failed to find the characteristic %s in service %s\n", WRITE_UUID, SERVICE_UUID);
        central_->disconnect();
        return false;
    }
    Serial.printf(" - Found our characteristic\n");
    initialWrites();
    return true;
}

bool DroidDepotProtocol::initialWrites() {
    if(writeChar_ < 0) {
        Serial.printf("No characteristic\n");
        return false;
    }

    progress("Sending the start-up commands (about 5 s)...");
    static const uint8_t init1[] = {0x22, 0x20, 0x01};
    static const uint8_t init2[] = {0x27, 0x42, 0x0f, 0x44, 0x44, 0x00, 0x1f, 0x00};
    static const uint8_t init3[] = {0x27, 0x42, 0x0f, 0x44, 0x44, 0x00, 0x18, 0x02};
    for(int i=0; i<4; i++) {
        central_->write(writeChar_, init1, sizeof(init1));
        delay(500);
    }
    for(int i=0; i<2; i++) {
        central_->write(writeChar_, init2, sizeof(init2));
        delay(500);
        central_->write(writeChar_, init3, sizeof(init3));
        delay(500);
    }
    Serial.printf("Initial writes done\n");

    return true;
}

bool DroidDepotProtocol::pairWith(const NodeDescription& node) {
    bb::rmt::printf("Pairing with DroidDepot\n");
    if(isPaired(node.addr)) {
        Serial.printf("Already paired with %s\n", node.addr.toString().c_str());
        return false;
    }

    if(connect(node.addr) == false) {
        Serial.printf("Could not connect\n");
        return false;
    }
    
    if(Protocol::pairWith(node) == false) return false;

    // DroidDepot mixes live on our side. Give a freshly paired droid the default mixes.
    MixManager& mgr = mixManager(node.addr);
    if(mgr.numMixes() == 0) DroidDepotTransmitter::setDefaultMixes(mgr);
    return true;
}

bool DroidDepotProtocol::transmitCommand(uint8_t *payload, uint8_t len) {
    // Says why when sending stops or starts again, once per change (not per packet).
    static int lastState = -1;
    int state;
    bool ok = false;
    if(central_ == nullptr) state = 1;
    else if(!central_->isConnected()) state = 2;
    else if(writeChar_ < 0) state = 3;
    else { ok = central_->write(writeChar_, payload, len); state = ok ? 0 : 4; }
    if(state != lastState) {
        static const char* why[] = {"sending", "not sending: no BLE central", "not sending: not connected",
                                    "not sending: no characteristic", "not sending: write failed"};
        Serial.printf("DroidDepot: %s (%d bytes)\n", why[state], len);
        lastState = state;
    }
    return ok;
}

uint8_t DroidDepotProtocol::numInputs(const NodeAddr& addr) {
    return NUM_INPUTS;
}

const std::string& DroidDepotProtocol::inputName(const NodeAddr& addr, InputID input) {
    if(input < NUM_INPUTS) return inputNames[input];
    return EMPTY;
}

InputID DroidDepotProtocol::inputWithName(const NodeAddr& addr, const std::string& name) {
    for(int i=0; i<NUM_INPUTS; i++) if(inputNames[i] == name) return i;
    return INPUT_INVALID;
}


#endif // BBR_HAS_COMMERCIAL_BLE