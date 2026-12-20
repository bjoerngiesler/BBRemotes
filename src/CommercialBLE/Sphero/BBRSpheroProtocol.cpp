#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRSpheroProtocol.h"
#include "BBRSpheroTransmitter.h"

#include <algorithm>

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
static const char* V1_ANSWER_CHR_UUID  = "22bb746f-2ba6-7554-2d6f-726568705327";   // only after the anti-DoS unlock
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
                                                         INPUT_NAME_EMOTE_0, INPUT_NAME_EMOTE_1, INPUT_NAME_EMOTE_2, INPUT_NAME_EMOTE_3, INPUT_NAME_EMOTE_4,
                                                         SpheroProtocol::INPUT_NAME_STANCE,
                                                         SpheroProtocol::INPUT_NAME_LIGHT_COLOR, SpheroProtocol::INPUT_NAME_LIGHT_LOGIC,
                                                         SpheroProtocol::INPUT_NAME_LIGHT_HOLO};
// DomeAngle last: stored mixes refer to inputs by position, so setups from before it keep their light buttons
static const std::vector<std::string> inputNamesBall_ = {INPUT_NAME_SPEED, INPUT_NAME_TURN_ANGLE, INPUT_NAME_TURN_RATE,
                                                         SpheroProtocol::INPUT_NAME_LIGHT_COLOR, SpheroProtocol::INPUT_NAME_LIGHT_BACK,
                                                         INPUT_NAME_DOME_ANGLE};

SpheroProtocol::SpheroProtocol() {
    seqnum_ = 0;
    initialChar_ = -1;
    controlChar_ = -1;
    connectedModel_ = MODEL_R2D2;
    answerChar_ = -1;
    resetBattery();
}

void SpheroProtocol::resetBattery() {
    batteryState_ = BATTERY_UNKNOWN;
    batteryVoltage_ = 0;
    asleep_ = false;
    powerQuerySeq_ = tripQuerySeq_ = -1;
    chargeCount_ = -1;
    secondsSinceCharge_ = -1;
    lowLimit_ = criticalLimit_ = 0;
    batteryAskedMs_ = 0;
}

std::string SpheroProtocol::batteryDescription() {
    char b[160];
    std::string s = batteryStateName(batteryState_);
    if(batteryVoltage_ > 0) { snprintf(b, sizeof b, ", %.2f V", batteryVoltage_); s += b; }
    if(lowLimit_ > 0 && criticalLimit_ > 0) {
        snprintf(b, sizeof b, " (its limits: low %.2f V, critical %.2f V)", lowLimit_, criticalLimit_);
        s += b;
    }
    if(chargeCount_ >= 0) { snprintf(b, sizeof b, ", %d charges", chargeCount_); s += b; }
    if(secondsSinceCharge_ >= 0) { snprintf(b, sizeof b, ", last %.1f h ago", secondsSinceCharge_ / 3600.0f); s += b; }
    return s;
}

const char* SpheroProtocol::batteryStateName(BatteryState s) {
    switch(s) {
    case BATTERY_CHARGING: return "charging";
    case BATTERY_OK:       return "OK";
    case BATTERY_LOW:      return "low";
    case BATTERY_CRITICAL: return "critical";
    default:               return "unknown";
    }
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

static const SpheroProtocol::CommandV1 CMD_V1_POWER_STATE = {0x00, 0x20};   // answer: version, state (1 charging, 2 OK, 3 low, 4 critical), voltage (1/100 V, 16 bit), ...
static const SpheroProtocol::CommandV1 CMD_V1_TRIP_POINTS = {0x00, 0x23};   // answer: low, critical (1/100 V, 16 bit each)
static const SpheroProtocol::CommandV1 CMD_V1_POWER_NOTIFY = {0x00, 0x21};   // 1 byte: 1 = tell power state changes
static const SpheroProtocol::Command CMD_V2_VOLTAGE_STATE = {0x0a, 0x13, 0x17};   // answer: 1 OK, 2 low, 3 critical
static const SpheroProtocol::Command CMD_V2_VOLTAGE = {0x0a, 0x13, 0x03};         // answer: 1/100 V, 16 bit
static const SpheroProtocol::CommandV1 CMD_V1_SLEEP    = {0x00, 0x22};   // 5 bytes: wakeup time (16 bit), macro, orbBasic line (16 bit); all 0
static const SpheroProtocol::CommandV1 CMD_V1_RGB_LED  = {0x02, 0x20};   // 4 bytes: red, green, blue, persist
static const SpheroProtocol::CommandV1 CMD_V1_BACK_LED = {0x02, 0x21};   // 1 byte: brightness

bool SpheroProtocol::setAwake(bool awake) {
    if(isAPIv1(connectedModel_)) {
        if(awake) {
            int wake = central_ != nullptr ? central_->characteristic(V1_BLE_SVC_UUID, V1_WAKE_CHR_UUID) : -1;
            if(wake < 0) return false;
            static const uint8_t one = 0x01;
            return central_->write(wake, &one, 1, true);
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
    initialChar_ = controlChar_ = answerChar_ = -1;
    rxBuf_.clear();
    resetBattery();
    connectedModel_ = model(addr);
    if(!connectDevice(addr)) return false;
    bool ok = isAPIv1(connectedModel_) ? connectAPIv1() : connectAPIv2(addr);
    if(!ok) return false;

    if(answerChar_ >= 0 && central_->subscribe(answerChar_)) {
        progress("Reading the battery state...");
        if(queryBattery()) Serial.printf(" - Battery: %s\n", batteryDescription().c_str());
        else Serial.printf(" - No answer to the battery query\n");
    } else Serial.printf(" - Can't receive the droid's answers (battery state unknown)\n");
    return true;
}

bool SpheroProtocol::connectAPIv2(const NodeAddr& addr) {
    initialChar_ = central_->characteristic(INITIAL_SVC_UUID, INITIAL_CHR_UUID);
    controlChar_ = central_->characteristic(CONTROL_SVC_UUID, CONTROL_CHR_UUID);
    if(initialChar_ >= 0 && controlChar_ < 0) {
        // Seen on BB-9E: in a low-power state it offers only the initial service. Unlock it and connect again.
        progress("The droid is in a low-power state: unlocking and connecting again...");
        initialWrites();
        central_->disconnect();
        delay(1500);
        if(!connectDevice(addr)) return false;
        initialChar_ = central_->characteristic(INITIAL_SVC_UUID, INITIAL_CHR_UUID);
        controlChar_ = central_->characteristic(CONTROL_SVC_UUID, CONTROL_CHR_UUID);
    }
    if(initialChar_ < 0 || controlChar_ < 0) {
        Serial.printf("Failed to find the %s characteristic\n", initialChar_ < 0 ? "initial" : "control");
        central_->disconnect();
        initialChar_ = controlChar_ = -1;
        return false;
    }
    Serial.printf(" - Found the characteristics\n");

    progress("Unlocking...");
    initialWrites();

    answerChar_ = controlChar_;   // answers come back as notifications on the control characteristic

    progress("Waking it up...");
    setAwake(true); // was sleep(false), which called the POSIX sleep() instead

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
    progress("Unlocking and waking it up...");
    // (with response: tested so on BB-8)
    const char* unlock = "011i3";
    central_->write(antiDoS, (const uint8_t*)unlock, strlen(unlock), true);
    if(txPower >= 0) {
        static const uint8_t power = 7;
        central_->write(txPower, &power, 1, true);
    }
    setAwake(true);
    delay(200);   // it ignores commands right after waking up
    Serial.printf("done.\n");
    answerChar_ = central_->characteristic(V1_CONTROL_SVC_UUID, V1_ANSWER_CHR_UUID);
    static const uint8_t notifyOn = 0x01;
    transmitCommandV1(CMD_V1_POWER_NOTIFY, &notifyOn, 1);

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
    return central_->write(initialChar_, (const uint8_t*)initial, strlen(initial), true);
}

void SpheroProtocol::requestBattery() {
    if(answerChar_ < 0) return;
    batteryAskedMs_ = millis() | 1;
    if(isAPIv1(connectedModel_)) {
        powerQuerySeq_ = seqnum_;
        transmitCommandV1(CMD_V1_POWER_STATE, nullptr, 0);
    } else {
        transmitCommand(CMD_V2_VOLTAGE, nullptr, 0);
        transmitCommand(CMD_V2_VOLTAGE_STATE, nullptr, 0);
    }
}

bool SpheroProtocol::queryBattery(unsigned long timeoutMs) {
    if(answerChar_ < 0) return false;
    batteryState_ = BATTERY_UNKNOWN;
    batteryAskedMs_ = millis() | 1;
    if(isAPIv1(connectedModel_)) {
        // both at once: BB-8 with a critical battery may go to sleep right after the first answer
        powerQuerySeq_ = seqnum_;
        transmitCommandV1(CMD_V1_POWER_STATE, nullptr, 0);
        tripQuerySeq_ = seqnum_;
        transmitCommandV1(CMD_V1_TRIP_POINTS, nullptr, 0);
    } else {
        transmitCommand(CMD_V2_VOLTAGE, nullptr, 0);
        transmitCommand(CMD_V2_VOLTAGE_STATE, nullptr, 0);
    }
    unsigned long start = millis();
    while(millis() - start < timeoutMs) {
        pollAnswers();
        // BB-8: also wait for the limits (an older firmware may not know the command: then until the timeout)
        if(batteryState_ != BATTERY_UNKNOWN && (tripQuerySeq_ < 0 || asleep_)) return true;
        delay(10);
    }
    return batteryState_ != BATTERY_UNKNOWN;
}

void SpheroProtocol::pollAnswers() {
    if(answerChar_ < 0 || central_ == nullptr) return;
    if(batteryAskedMs_ != 0 && millis() - batteryAskedMs_ > BATTERY_POLL_MS && !asleep_) requestBattery();
    std::vector<uint8_t> data;
    bool got = false;
    while(central_->receive(answerChar_, data)) {
        rxBuf_.insert(rxBuf_.end(), data.begin(), data.end());
        got = true;
    }
    if(got) {
        if(isAPIv1(connectedModel_)) parseAnswersV1();
        else parseAnswersV2();
        if(rxBuf_.size() > 512) rxBuf_.clear();   // garbage
    }
    if(isConnected() && millis() - telemetryMs_ >= 1000) sendBatteryTelemetry();
}

// The battery as telemetry; the details (charge count, the droid's limits) in the log, when they change
void SpheroProtocol::sendBatteryTelemetry() {
    telemetryMs_ = millis();
    if(pairedNodes().empty()) return;
    Telemetry t;
    t.activeTransmitter = true;   // a Sphero droid takes one connection, and it's ours: nobody to take over from
    t.batteryVoltage = batteryVoltage_;
    switch(batteryState_) {
    case BATTERY_LOW: t.batteryStatus = Telemetry::STATUS_DEGRADED; break;
    case BATTERY_CRITICAL: t.batteryStatus = Telemetry::STATUS_ERROR; break;
    case BATTERY_UNKNOWN: t.batteryStatus = batteryVoltage_ > 0 ? Telemetry::STATUS_OK : Telemetry::STATUS_NA; break;
    default: t.batteryStatus = Telemetry::STATUS_OK; break;   // OK, charging
    }
    if(asleep_ && t.batteryStatus != Telemetry::STATUS_ERROR) t.batteryStatus = Telemetry::STATUS_DEGRADED;
    t.overallStatus = t.batteryStatus == Telemetry::STATUS_NA ? Telemetry::STATUS_OK : t.batteryStatus;
    std::string d = batteryDescription() + (asleep_ ? ", asleep" : "");
    if(batteryState_ != BATTERY_UNKNOWN && d != loggedBattery_) { bb::rmt::printf("Sphero battery: %s\n", d.c_str()); loggedBattery_ = d; }
    telemetryReceived(pairedNodes()[0].addr, 0, t);
}

bool SpheroProtocol::retrieveModel(const NodeDescription& node, uint8_t& droidType, std::string& modelName) {
    bool ball = isBall(model(node.addr));
    droidType = ball ? DROID_TYPE_BALANCING_2AXIS : DROID_TYPE_DIFFERENTIAL;
    modelName = ball ? "BB8" : "R2";
    return true;
}

// API v1: answers FF FF code seq dlen data... checksum; messages FF FE id dlen(16 bit) data... checksum.
// dlen counts data and checksum.
void SpheroProtocol::parseAnswersV1() {
    size_t i = 0;
    while(true) {
        while(i + 1 < rxBuf_.size() && !(rxBuf_[i] == 0xff && (rxBuf_[i+1] == 0xff || rxBuf_[i+1] == 0xfe))) i++;
        if(i + 5 > rxBuf_.size()) break;
        bool async = rxBuf_[i+1] == 0xfe;
        size_t dlen = async ? (size_t(rxBuf_[i+3]) << 8 | rxBuf_[i+4]) : rxBuf_[i+4];
        size_t start = i + 5, total = 5 + dlen;
        if(i + total > rxBuf_.size()) break;
        const uint8_t* d = &rxBuf_[start];
        size_t n = dlen > 0 ? dlen - 1 : 0;   // without the checksum
        if(async) {
            uint8_t id = rxBuf_[i+2];
            if(id == 0x01 && n >= 1) {   // power state changed
                static const BatteryState STATES[] = {BATTERY_UNKNOWN, BATTERY_CHARGING, BATTERY_OK, BATTERY_LOW, BATTERY_CRITICAL};
                batteryState_ = d[0] <= 4 ? STATES[d[0]] : BATTERY_UNKNOWN;
                Serial.printf("Sphero: battery now %s\n", batteryStateName(batteryState_));
            } else if(id == 0x14) {      // seen right before BB-8 stops answering
                asleep_ = true;
                Serial.printf("Sphero: the droid is going to sleep (battery %s)\n", batteryStateName(batteryState_));
            }
        } else {
            asleep_ = false;
            if(powerQuerySeq_ >= 0 && rxBuf_[i+3] == uint8_t(powerQuerySeq_) && rxBuf_[i+2] == 0x00 && n >= 4) {
                static const BatteryState STATES[] = {BATTERY_UNKNOWN, BATTERY_CHARGING, BATTERY_OK, BATTERY_LOW, BATTERY_CRITICAL};
                batteryState_ = d[1] <= 4 ? STATES[d[1]] : BATTERY_UNKNOWN;
                batteryVoltage_ = (uint16_t(d[2]) << 8 | d[3]) / 100.0f;
                if(n >= 8) {   // then the number of charges and the seconds since the last one
                    chargeCount_ = uint16_t(d[4]) << 8 | d[5];
                    secondsSinceCharge_ = uint16_t(d[6]) << 8 | d[7];
                }
                powerQuerySeq_ = -1;
            } else if(tripQuerySeq_ >= 0 && rxBuf_[i+3] == uint8_t(tripQuerySeq_)) {
                if(rxBuf_[i+2] == 0x00 && n >= 4) {
                    lowLimit_ = (uint16_t(d[0]) << 8 | d[1]) / 100.0f;
                    criticalLimit_ = (uint16_t(d[2]) << 8 | d[3]) / 100.0f;
                }
                tripQuerySeq_ = -1;   // answered, also with an error (a firmware without the command)
            }
        }
        i += total;
    }
    rxBuf_.erase(rxBuf_.begin(), rxBuf_.begin() + std::min(i, rxBuf_.size()));
}

// API v2: SOP flags [target] [source] device command seq [error, for answers] data... checksum EOP, escaped
void SpheroProtocol::parseAnswersV2() {
    size_t consumed = 0;
    while(true) {
        auto sop = std::find(rxBuf_.begin() + consumed, rxBuf_.end(), SOP);
        if(sop == rxBuf_.end()) { consumed = rxBuf_.size(); break; }
        auto eop = std::find(sop, rxBuf_.end(), EOP);
        if(eop == rxBuf_.end()) { consumed = sop - rxBuf_.begin(); break; }
        std::vector<uint8_t> p;
        for(auto it = sop + 1; it != eop; ++it) {
            if(*it == ESC && it + 1 != eop) {
                ++it;
                p.push_back(*it == ESC_ESC ? ESC : *it == ESC_SOP ? SOP : *it == ESC_EOP ? EOP : *it);
            } else p.push_back(*it);
        }
        consumed = (eop - rxBuf_.begin()) + 1;
        if(p.size() < 5) continue;
        uint8_t flags = p[0];
        size_t j = 1;
        if(flags & 0x10) j++;
        if(flags & 0x20) j++;
        if(j + 3 > p.size()) continue;
        uint8_t did = p[j], cid = p[j+1];
        j += 3;
        if(!(flags & 0x01)) continue;   // a message of its own: nothing we use yet
        asleep_ = false;
        if(j >= p.size() || p[j] != 0) continue;   // error code
        j++;
        size_t n = p.size() - 1 - j;   // data without the checksum
        if(did == 0x13 && cid == 0x03 && n >= 2) batteryVoltage_ = (uint16_t(p[j]) << 8 | p[j+1]) / 100.0f;
        if(did == 0x13 && cid == 0x17 && n >= 1) {
            static const BatteryState STATES[] = {BATTERY_UNKNOWN, BATTERY_OK, BATTERY_LOW, BATTERY_CRITICAL};
            batteryState_ = p[j] <= 3 ? STATES[p[j]] : BATTERY_UNKNOWN;
        }
    }
    rxBuf_.erase(rxBuf_.begin(), rxBuf_.begin() + std::min(consumed, rxBuf_.size()));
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