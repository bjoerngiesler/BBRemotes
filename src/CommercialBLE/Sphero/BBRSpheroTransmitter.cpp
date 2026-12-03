#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRSpheroTransmitter.h"
#include "BBRSpheroProtocol.h"

#include <string>
#include <vector>
#include <map>

using namespace bb;
using namespace bb::rmt;

static const SpheroProtocol::Command CMD_MOVE = {0x0a, 0x16, 0x07};   // 4 bytes: speed, heading (16 bit, big endian), flags (1 = reverse)
static const SpheroProtocol::Command CMD_RAW = {0x0a, 0x16, 0x01};    // 4 bytes: left mode, left power, right mode, right power (mode 0 off, 1 forward, 2 reverse)
static const SpheroProtocol::Command CMD_ANIM = {0x0a, 0x17, 0x05};   // 2 bytes: 0x00, num
static const SpheroProtocol::Command CMD_232 = {0x0a, 0x17, 0x0d};    // 0x01 -- 3-leg mode, 0x02 -- 2-leg mode
// 4 bytes: float32 degree. To R2-D2's second processor (target 0x12), as open-source Sphero libraries do.
static const SpheroProtocol::Command CMD_DOME = {0x1a, 0x17, 0x0f, 0x12};
static const SpheroProtocol::Command CMD_HOLO = {0x0a, 0x1a, 0x0e};   // 3 bytes: 0x00, 0x80, intensity


SpheroTransmitter::SpheroTransmitter(SpheroProtocol *proto): TransmitterBase<SpheroProtocol>(proto) {
    lastEmote0_ = 0;
    lastEmote1_ = 0;
    lastEmote2_ = 0;
    lastEmote3_ = 0;
    lastEmote4_ = 0;

    sleeping_ = true;
    turnAngle_ = 0;
    domeAngle_ = 0;
    heading_ = 0;
    lastMs_ = 0;
    threeLegs_ = false;
    lastMovingMs_ = 0;
    stanceChangeMs_ = 0;

    // If we're already paired (e.g. loaded from storage), make sure there are mixes -- but don't overwrite
    // stored ones. If we're not paired yet, SpheroProtocol::pairWith() sets the defaults.
    if(proto->pairedNodes().size() == 1) {
        MixManager& mgr = proto->mixManager();
        if(mgr.numMixes() == 0) setDefaultMixes(mgr, proto->model(proto->pairedNodes()[0].addr));
    }
}

void SpheroTransmitter::setDefaultMixes(MixManager& mgr, SpheroProtocol::Model model) {
    if(SpheroProtocol::isBall(model)) {
        mgr.setMix(SpheroProtocol::INPUT_TURN_RATE,   AxisMix(AXIS_JOY_H, INTERP_LIN_CENTERED));
        mgr.setMix(SpheroProtocol::INPUT_SPEED,       AxisMix(AXIS_JOY_V, INTERP_LIN_CENTERED));
        return;
    }
    mgr.setMix(SpheroProtocol::INPUT_TURN_RATE,   AxisMix(AXIS_JOY_H, INTERP_LIN_CENTERED));
    mgr.setMix(SpheroProtocol::INPUT_SPEED,       AxisMix(AXIS_JOY_V, INTERP_LIN_CENTERED));
    mgr.setMix(SpheroProtocol::INPUT_DOME_ANGLE,  AxisMix(AXIS_ROT_R, INTERP_LIN_CENTERED));   // the remote's roll: the dome follows it
    mgr.setMix(SpheroProtocol::INPUT_EMOTE_0,     AxisMix(AXIS_BTN1, INTERP_LIN_POSITIVE));
    mgr.setMix(SpheroProtocol::INPUT_EMOTE_1,     AxisMix(AXIS_BTN2, INTERP_LIN_POSITIVE));
    mgr.setMix(SpheroProtocol::INPUT_EMOTE_2,     AxisMix(AXIS_BTN3, INTERP_LIN_POSITIVE));
    mgr.setMix(SpheroProtocol::INPUT_EMOTE_3,     AxisMix(AXIS_BTN4, INTERP_LIN_POSITIVE));
}


bool SpheroTransmitter::transmit() {
    const MixManager& mgr = protocol_->mixManager();
    if(protocol_->pairedNodes().size() == 0) return false;
    protocol_->pollAnswers();
    SpheroProtocol::Model model = protocol_->connectedModel();
    if(!SpheroProtocol::isBall(model)) return transmitR2(mgr);
    if(SpheroProtocol::isAPIv1(model)) return transmitBallV1(mgr);
    return transmitBallV2(mgr);
}

// A ball droid only rolls at a speed towards a heading (clockwise degrees from where it was when it woke up). It
// turns on the spot at speed 0. Turn Angle sets the heading ([-1, 1] is +-180 degrees); Turn Rate turns it.
void SpheroTransmitter::ballSpeedHeading(const MixManager& mgr, float& speed, uint16_t& heading) {
    unsigned long now = millis();
    float dt = lastMs_ == 0 ? 0 : (now - lastMs_) / 1000.0f;
    if(dt > 0.1f) dt = 0.1f;   // after a pause, don't jump
    lastMs_ = now;

    AxisMix mix;
    speed = constrain(computeMix(mgr.mixForInput(SpheroProtocol::INPUT_SPEED)), -1.0f, 1.0f);
    if((mix = mgr.mixForInput(SpheroProtocol::INPUT_TURN_ANGLE)).isValid()) {
        heading_ = computeMix(mix) * 180.0f;
    } else if((mix = mgr.mixForInput(SpheroProtocol::INPUT_TURN_RATE)).isValid()) {
        heading_ += computeMix(mix) * MAX_TURN_RATE * dt;   // positive turns right, as on the R2 class
    }
    heading_ = fmodf(heading_, 360.0f);
    if(heading_ < 0) heading_ += 360.0f;
    heading = uint16_t(heading_) % 360;
}

static const SpheroProtocol::CommandV1 CMD_V1_ROLL = {0x02, 0x30};   // 4 bytes: speed, heading (16 bit, big endian), state (1 = go)

// BB-8: API v1 has no reverse, so reverse rolls towards the opposite heading.
bool SpheroTransmitter::transmitBallV1(const MixManager& mgr) {
    float speed;
    uint16_t h;
    ballSpeedHeading(mgr, speed, h);
    if(speed < 0) h = (h + 180) % 360;
    uint8_t rollBuf[4] = {uint8_t(fabs(speed) * 255.0f), uint8_t(h >> 8), uint8_t(h & 0xff), 0x01};
    return protocol_->transmitCommandV1(CMD_V1_ROLL, rollBuf, 4);
}

// BB-9E: drive with heading, as R2-D2's Turn Angle mode, with its reverse flag.
bool SpheroTransmitter::transmitBallV2(const MixManager& mgr) {
    float speed;
    uint16_t h;
    ballSpeedHeading(mgr, speed, h);
    uint8_t moveBuf[4] = {uint8_t(fabs(speed) * 255.0f), uint8_t(h >> 8), uint8_t(h & 0xff), uint8_t(speed < 0 ? 1 : 0)};
    return protocol_->transmitCommand(CMD_MOVE, moveBuf, 4);
}

bool SpheroTransmitter::transmitR2(const MixManager& mgr) {
    float dome = 0;
    const NodeDescription& descr = protocol_->pairedNodes()[0];
    const NodeAddr& addr = descr.addr;
    AxisMix mix;

    // The dome only takes absolute positions. Dome Angle: [-1, 1] is +-180 degrees, so a roll axis (degrees)
    // turns the dome by as much as the remote is rolled. Dome Rate: integrated here.
    if((mix = mgr.mixForInput(SpheroProtocol::INPUT_DOME_ANGLE)).isValid()) {
        dome = computeMix(mix) * 180.0f;
    } else if((mix = mgr.mixForInput(SpheroProtocol::INPUT_DOME_RATE)).isValid()) {
        domeAngle_ += computeMix(mix) * 1.8f;
        dome = domeAngle_;
    }
    dome = constrain(dome, -MAX_DOME_ANGLE, MAX_DOME_ANGLE);
    domeAngle_ = constrain(domeAngle_, -MAX_DOME_ANGLE, MAX_DOME_ANGLE);
    uint8_t floatBuf[4];
    floatToBuf(dome, floatBuf);
    protocol_->transmitCommand(CMD_DOME, floatBuf, 4);

    float speed = computeMix(mgr.mixForInput(SpheroProtocol::INPUT_SPEED));   // [-1, 1]

    // R2-D2 lowers its third leg by itself when it starts driving; R2-Q5 doesn't and falls over. Lower it before
    // driving (and hold still while it does), raise it when it has stood still for a while.
    if(protocol_->connectedModel() == SpheroProtocol::MODEL_R2Q5) {
        float turn = computeMix(mgr.mixForInput(SpheroProtocol::INPUT_TURN_RATE));
        bool moving = fabs(speed) > 0.05f || fabs(turn) > 0.05f;
        unsigned long now = millis();
        if(moving) lastMovingMs_ = now;
        if(moving && !threeLegs_) {
            uint8_t legs = 0x01;
            protocol_->transmitCommand(CMD_232, &legs, 1);
            threeLegs_ = true;
            stanceChangeMs_ = now;
        } else if(!moving && threeLegs_ && now - lastMovingMs_ > TWO_LEGS_AFTER_MS) {
            uint8_t legs = 0x02;
            protocol_->transmitCommand(CMD_232, &legs, 1);
            threeLegs_ = false;
            stanceChangeMs_ = now;
        }
        if(now - stanceChangeMs_ < STANCE_CHANGE_MS) {   // the legs are moving: don't drive
            uint8_t rawBuf[4] = {0, 0, 0, 0};
            protocol_->transmitCommand(CMD_RAW, rawBuf, 4);
            return true;
        }
    }

    if((mix = mgr.mixForInput(SpheroProtocol::INPUT_TURN_ANGLE)).isValid()) {
        // Turn Angle: the droid holds an absolute heading, [-1, 1] is +-180 degrees
        float heading = computeMix(mix) * 180.0f;
        if(heading < 0) heading += 360.0f;
        uint16_t h = uint16_t(heading) % 360;
        uint8_t moveBuf[4] = {uint8_t(fabs(speed) * 255.0f), uint8_t(h >> 8), uint8_t(h & 0xff), uint8_t(speed < 0 ? 1 : 0)};
        protocol_->transmitCommand(CMD_MOVE, moveBuf, 4);
    } else {
        // Turn Rate (or none): raw motors, mixed differentially like Droid Depot. Positive turn turns right.
        float turn = computeMix(mgr.mixForInput(SpheroProtocol::INPUT_TURN_RATE));
        float left = constrain(speed + turn, -1.0f, 1.0f);
        float right = constrain(speed - turn, -1.0f, 1.0f);
        uint8_t rawBuf[4] = {uint8_t(left > 0 ? 1 : left < 0 ? 2 : 0), uint8_t(fabs(left) * 255.0f),
                             uint8_t(right > 0 ? 1 : right < 0 ? 2 : 0), uint8_t(fabs(right) * 255.0f)};
        protocol_->transmitCommand(CMD_RAW, rawBuf, 4);
    }

    uint8_t emoteBuf[2];
    float emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_0)));
    if(emote > 0.5 && emote != lastEmote0_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 0;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote0_ = emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_1)));
    if(emote > 0.5 && emote != lastEmote1_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 1;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote1_ = emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_2)));
    if(emote > 0.5 && emote != lastEmote2_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 2;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote2_ = emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_3)));
    if(emote > 0.5 && emote != lastEmote3_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 3;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote3_ = emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_4)));
    if(emote > 0.5 && emote != lastEmote4_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 4;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote4_ = emote;
    
    return true;
}

bool SpheroTransmitter::sleep(bool onoff) {
    SpheroProtocol* p = (SpheroProtocol*)protocol_;

    p->setAwake(!onoff);
    sleeping_ = onoff;
    
    return true;
}

void SpheroTransmitter::floatToBuf(float f, uint8_t *buf) {
    buf[0] = ((uint8_t*)&f)[3];
    buf[1] = ((uint8_t*)&f)[2];
    buf[2] = ((uint8_t*)&f)[1];
    buf[3] = ((uint8_t*)&f)[0];
}

#endif // BBR_HAS_COMMERCIAL_BLE