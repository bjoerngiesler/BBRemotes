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

// API v1 (BB-8): commands go to the robot control service; the BLE service unlocks it ("anti-DoS"), sets the
// transmit power and wakes the droid up
static const char* V1_CONTROL_SVC_UUID = "22bb746f-2ba0-7554-2d6f-726568705327";
static const char* V1_COMMAND_CHR_UUID = "22bb746f-2ba1-7554-2d6f-726568705327";
static const char* V1_BLE_SVC_UUID     = "22bb746f-2bb0-7554-2d6f-726568705327";
static const char* V1_ANTIDOS_CHR_UUID = "22bb746f-2bbd-7554-2d6f-726568705327";
static const char* V1_TXPOWER_CHR_UUID = "22bb746f-2bb2-7554-2d6f-726568705327";
static const char* V1_WAKE_CHR_UUID    = "22bb746f-2bbf-7554-2d6f-726568705327";

static const uint8_t ESC = 0xAB;
static const uint8_t SOP = 0x8D;
static const uint8_t EOP = 0xD8;
static const uint8_t ESC_ESC = 0x23;
static const uint8_t ESC_SOP = 0x05;
static const uint8_t ESC_EOP = 0x50;

// In the order of SpheroProtocol::Inputs. The ball class's are the first three of the R2 class's, so the IDs are
// the same.
static const std::vector<std::string> inputNamesR2_ = {INPUT_NAME_SPEED, INPUT_NAME_TURN_ANGLE, INPUT_NAME_TURN_RATE, INPUT_NAME_DOME_ANGLE, INPUT_NAME_DOME_RATE, 
                                                         INPUT_NAME_EMOTE_0, INPUT_NAME_EMOTE_1, INPUT_NAME_EMOTE_2, INPUT_NAME_EMOTE_3, INPUT_NAME_EMOTE_4};
static const std::vector<std::string> inputNamesBall_ = {INPUT_NAME_SPEED, INPUT_NAME_TURN_ANGLE, INPUT_NAME_TURN_RATE};

SpheroProtocol::SpheroProtocol() {
    seqnum_ = 0;
    initialChar_ = -1;
    controlChar_ = -1;
    connectedModel_ = MODEL_R2D2;
}

SpheroProtocol::Model SpheroProtocol::modelForName(const std::string& name) {
    if(name.rfind("D2-", 0) == 0) return MODEL_R2D2;
    if(name.rfind("Q5-", 0) == 0) return MODEL_R2Q5;
    if(name.rfind("GB-", 0) == 0) return MODEL_BB9E;
    if(name.rfind("BB-", 0) == 0) return MODEL_BB8;
    return MODEL_UNKNOWN;
}

const char* SpheroProtocol::modelDisplayName(Model m) {
    switch(m) {
    case MODEL_R2D2: return "R2-D2";
    case MODEL_R2Q5: return "R2-Q5";
    case MODEL_BB9E: return "BB-9E";
    case MODEL_BB8:  return "BB-8";
    default:         return "";
    }
}

SpheroProtocol::Model SpheroProtocol::model(const NodeAddr& addr) {
    Model m = MODEL_UNKNOWN;
    for(auto& n: pairedNodes_) if(n.addr == addr) m = modelForName(std::string(n.name));
    if(m == MODEL_UNKNOWN) for(auto& n: discoveredNodes_) if(n.addr == addr) m = modelForName(std::string(n.name));
    return m == MODEL_UNKNOWN ? MODEL_R2D2 : m;
}

const std::vector<std::string>& SpheroProtocol::inputNames(const NodeAddr& addr) {
    return isBall(model(addr)) ? inputNamesBall_ : inputNamesR2_;
}

uint8_t SpheroProtocol::numTransmitterTypes() { return 1; }

Transmitter* SpheroProtocol::createTransmitter(uint8_t transmitterType) {
    if(transmitter_ == nullptr) transmitter_ = new SpheroTransmitter(this);
    return transmitter_;
}

bool SpheroProtocol::isAcceptableForDiscovery(const std::string& name) {
    return modelForName(name) != MODEL_UNKNOWN;
}

bool SpheroProtocol::syncInputs(const NodeDescription& descr) {
    inputs_[descr.addr] = inputNames(descr.addr);
    return true;
}

static const std::string EMPTY("");

uint8_t SpheroProtocol::numInputs(const NodeAddr& addr) {
    return inputNames(addr).size();
}

const std::string& SpheroProtocol::inputName(const NodeAddr& addr, InputID input) {
    const std::vector<std::string>& names = inputNames(addr);
    if(input < names.size()) return names[input];
    return EMPTY;
}

InputID SpheroProtocol::inputWithName(const NodeAddr& addr, const std::string& name) {
    const std::vector<std::string>& names = inputNames(addr);
    for(unsigned int i=0; i<names.size(); i++) if(names[i] == name) return i;
    return INPUT_INVALID;
}

static const SpheroProtocol::Command CMD_WAKEUP = {0x0a, 0x13, 0x0d}; // no args
static const SpheroProtocol::Command CMD_SLEEP  = {0x0a, 0x13, 0x01}; // no args

static const SpheroProtocol::CommandV1 CMD_V1_SLEEP    = {0x00, 0x22};   // 5 bytes: wakeup time (16 bit), macro, orbBasic line (16 bit); all 0
static const SpheroProtocol::CommandV1 CMD_V1_RGB_LED  = {0x02, 0x20};   // 4 bytes: red, green, blue, persist
static const SpheroProtocol::CommandV1 CMD_V1_BACK_LED = {0x02, 0x21};   // 1 byte: brightness

bool SpheroProtocol::setAwake(bool awake) {
    if(isAPIv1(connectedModel_)) {
        if(awake) {
            int wake = central_ != nullptr ? central_->characteristic(V1_BLE_SVC_UUID, V1_WAKE_CHR_UUID) : -1;
            if(wake < 0) return false;
            static const uint8_t one = 0x01;
            return central_->write(wake, &one, 1);
        }
        static const uint8_t zeros[5] = {0, 0, 0, 0, 0};
        return transmitCommandV1(CMD_V1_SLEEP, zeros, sizeof(zeros));
    }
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
    if(mgr.numMixes() == 0) SpheroTransmitter::setDefaultMixes(mgr, modelForName(std::string(descr.name)));
    return true;
}


bool SpheroProtocol::connect(const NodeAddr& addr) {
    initialChar_ = controlChar_ = -1;
    connectedModel_ = model(addr);
    if(!connectDevice(addr)) return false;
    return isAPIv1(connectedModel_) ? connectAPIv1() : connectAPIv2();
}

bool SpheroProtocol::connectAPIv2() {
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

bool SpheroProtocol::connectAPIv1() {
    controlChar_ = central_->characteristic(V1_CONTROL_SVC_UUID, V1_COMMAND_CHR_UUID);
    int antiDoS = central_->characteristic(V1_BLE_SVC_UUID, V1_ANTIDOS_CHR_UUID);
    int txPower = central_->characteristic(V1_BLE_SVC_UUID, V1_TXPOWER_CHR_UUID);
    if(controlChar_ < 0 || antiDoS < 0) {
        Serial.printf("Failed to find the BB-8 %s characteristic\n", controlChar_ < 0 ? "command" : "anti-DoS");
        central_->disconnect();
        controlChar_ = -1;
        return false;
    }
    Serial.printf(" - Found the characteristics\n");

    // Unlock the droid, set the transmit power (7: as the Sphero app does), wake it up
    Serial.printf(" - Unlocking and waking up... ");
    const char* unlock = "011i3";
    central_->write(antiDoS, (const uint8_t*)unlock, strlen(unlock));
    if(txPower >= 0) {
        static const uint8_t power = 7;
        central_->write(txPower, &power, 1);
    }
    setAwake(true);
    delay(200);   // it ignores commands right after waking up
    Serial.printf("done.\n");

    // Show that we're connected: body blue, back LED on (where BB-8's rear is: heading 0 points away from it)
    static const uint8_t blue[4] = {0x00, 0x40, 0xff, 0x00};
    transmitCommandV1(CMD_V1_RGB_LED, blue, sizeof(blue));
    static const uint8_t backLED = 0xff;
    transmitCommandV1(CMD_V1_BACK_LED, &backLED, 1);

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

// API v1 packet: SOP1 0xFF, SOP2 (0xFC | 0x02 reset the inactivity timeout | 0x01 answer), device ID, command ID,
// sequence number, data length (payload + checksum), payload, checksum (sum from the device ID on, inverted).
// No escaping. We don't read the answers, but ask for them as Sphero's own apps do.
bool SpheroProtocol::transmitCommandV1(const CommandV1& cmd, const uint8_t *payload, uint8_t len) {
    if(controlChar_ < 0 || central_ == nullptr) return false;
    uint8_t buf[64];
    if(len > sizeof(buf) - 7) return false;
    unsigned int i = 0;
    buf[i++] = 0xFF;
    buf[i++] = 0xFF;
    buf[i++] = cmd.did;
    buf[i++] = cmd.cid;
    buf[i++] = seqnum_++;
    buf[i++] = len + 1;
    for(int ii=0; ii<len; ii++) buf[i++] = payload[ii];
    uint8_t checksum = 0;
    for(unsigned int ii=2; ii<i; ii++) checksum += buf[ii];
    buf[i++] = checksum ^ 0xff;
    return central_->write(controlChar_, buf, i);
}

#endif // BBR_HAS_COMMERCIAL_BLE