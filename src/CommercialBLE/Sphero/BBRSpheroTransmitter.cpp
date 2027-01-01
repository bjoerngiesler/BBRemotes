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
    stillSent_ = false;
    colorIndex_ = 0;
    logicOn_ = true;    // what the droids start with
    holoOn_ = false;
    backOn_ = true;     // BB-8: we switch it on when connecting
    threeLegs_ = false;
    manualThreeLegs_ = false;
    lastStance_ = 0;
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
    // Turn rate is left positive (INPUT_NAME_TURN_RATE): stick right turns right with the inverted mix
    if(SpheroProtocol::isBall(model)) {
        mgr.setMix(SpheroProtocol::INPUT_TURN_RATE,   AxisMix(AXIS_JOY_H, INTERP_LIN_CENTERED_INV));
        mgr.setMix(SpheroProtocol::INPUT_SPEED,       AxisMix(AXIS_JOY_V, INTERP_LIN_CENTERED));
        return;
    }
    mgr.setMix(SpheroProtocol::INPUT_TURN_RATE,   AxisMix(AXIS_JOY_H, INTERP_LIN_CENTERED_INV));
    mgr.setMix(SpheroProtocol::INPUT_SPEED,       AxisMix(AXIS_JOY_V, INTERP_LIN_CENTERED));
    mgr.setMix(SpheroProtocol::INPUT_DOME_ANGLE,  AxisMix(AXIS_ROT_R, INTERP_LIN_CENTERED));   // the remote's roll: the dome follows it
    mgr.setMix(SpheroProtocol::INPUT_EMOTE_0,     AxisMix(AXIS_BTN1, INTERP_LIN_POSITIVE));
    mgr.setMix(SpheroProtocol::INPUT_EMOTE_1,     AxisMix(AXIS_BTN2, INTERP_LIN_POSITIVE));
    mgr.setMix(SpheroProtocol::INPUT_EMOTE_2,     AxisMix(AXIS_BTN3, INTERP_LIN_POSITIVE));
    mgr.setMix(SpheroProtocol::INPUT_EMOTE_3,     AxisMix(AXIS_BTN4, INTERP_LIN_POSITIVE));
}


static const SpheroProtocol::CommandV1 CMD_V1_RGB_LED  = {0x02, 0x20};   // 4 bytes: red, green, blue, persist
static const SpheroProtocol::CommandV1 CMD_V1_BACK_LED = {0x02, 0x21};   // 1 byte: brightness

// API v2 LEDs by 16-bit mask, one value byte per set bit, lowest bit first. R2 class (tested on both): bits 0-2
// front red/green/blue, 3 logic displays, 4-6 back red/green/blue, 7 holoprojector. BB-9E takes bits 0-2 (which
// light that is: to be seen) and refuses bit 7.
static void setLEDs(SpheroProtocol* p, uint16_t mask, const uint8_t* values, uint8_t n) {
    uint8_t buf[2 + 16];
    buf[0] = mask >> 8;
    buf[1] = mask & 0xff;
    for(uint8_t i = 0; i < n && i < 16; i++) buf[2 + i] = values[i];
    p->transmitCommand(CMD_HOLO, buf, 2 + n);
}

bool SpheroTransmitter::pressed(const MixManager& mgr, const char* input) {
    const NodeAddr& addr = protocol_->pairedNodes()[0].addr;
    InputID id = protocol_->inputWithName(addr, input);
    float v = id == INPUT_INVALID ? 0 : computeMix(mgr.mixForInput(id));
    float& last = lastButtons_[input];
    bool p = v > 0.5f && last <= 0.5f;
    last = v;
    return p;
}

// The light buttons: a press each
void SpheroTransmitter::handleLights(const MixManager& mgr) {
    static const uint8_t COLORS[][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {0, 255, 255},
                                        {255, 0, 255}, {255, 255, 255}, {0, 0, 0}};
    static const uint8_t NUM_COLORS = sizeof(COLORS) / sizeof(COLORS[0]);
    SpheroProtocol::Model model = protocol_->connectedModel();

    if(pressed(mgr, SpheroProtocol::INPUT_NAME_LIGHT_COLOR)) {
        const uint8_t* c = COLORS[colorIndex_];
        colorIndex_ = (colorIndex_ + 1) % NUM_COLORS;
        if(SpheroProtocol::isAPIv1(model)) {
            uint8_t buf[4] = {c[0], c[1], c[2], 0};
            protocol_->transmitCommandV1(CMD_V1_RGB_LED, buf, 4);
        } else if(SpheroProtocol::isBall(model)) {
            setLEDs(protocol_, 0x0007, c, 3);
        } else {
            uint8_t both[6] = {c[0], c[1], c[2], c[0], c[1], c[2]};   // front and back
            setLEDs(protocol_, 0x0077, both, 6);
        }
    }
    if(pressed(mgr, SpheroProtocol::INPUT_NAME_LIGHT_LOGIC)) {
        logicOn_ = !logicOn_;
        uint8_t v = logicOn_ ? 255 : 0;
        setLEDs(protocol_, 0x0008, &v, 1);
    }
    if(pressed(mgr, SpheroProtocol::INPUT_NAME_LIGHT_HOLO)) {
        holoOn_ = !holoOn_;
        uint8_t v = holoOn_ ? 255 : 0;
        setLEDs(protocol_, 0x0080, &v, 1);
    }
    if(pressed(mgr, SpheroProtocol::INPUT_NAME_LIGHT_BACK)) {
        backOn_ = !backOn_;
        uint8_t v = backOn_ ? 255 : 0;
        protocol_->transmitCommandV1(CMD_V1_BACK_LED, &v, 1);
    }
}

bool SpheroTransmitter::transmit() {
    const MixManager& mgr = protocol_->mixManager();
    if(protocol_->pairedNodes().size() == 0) return false;
    protocol_->pollAnswers();
    handleLights(mgr);
    SpheroProtocol::Model model = protocol_->connectedModel();
    if(!SpheroProtocol::isBall(model)) return transmitR2(mgr);
    if(SpheroProtocol::isAPIv1(model)) return transmitBallV1(mgr);
    return transmitBallV2(mgr);
}

// A ball droid only rolls at a speed towards a heading (clockwise degrees from where it was when it woke up). It
// turns on the spot at speed 0. Turn Angle sets the heading ([-1, 1] is +-180 degrees); Turn Rate turns it.
// Dome Angle looks around while standing: the heading sent is off by up to MAX_LOOK_ANGLE, the droid's own heading
// stays, so it turns back when the input returns to 0 -- or starts rolling, where looking does nothing.
void SpheroTransmitter::ballSpeedHeading(const MixManager& mgr, float& speed, uint16_t& heading) {
    unsigned long now = millis();
    float dt = lastMs_ == 0 ? 0 : (now - lastMs_) / 1000.0f;
    if(dt > 0.1f) dt = 0.1f;   // after a pause, don't jump
    lastMs_ = now;

    AxisMix mix;
    speed = constrain(computeMix(mgr.mixForInput(SpheroProtocol::INPUT_SPEED)), -1.0f, 1.0f);
    // A centred stick isn't exactly 0 (8-bit axes: about -0.004). Negative means "turn round" on BB-8, so at rest it
    // faced backwards, and stick forward turned it round (seen 2026-12-10): below 1 % it's 0.
    if(fabsf(speed) < 0.01f) speed = 0;
    // Turn angle and turn rate are left positive (BBRTypes.h); the droid's heading counts clockwise
    if((mix = mgr.mixForInput(SpheroProtocol::INPUT_TURN_ANGLE)).isValid()) {
        heading_ = -computeMix(mix) * 180.0f;
    } else if((mix = mgr.mixForInput(SpheroProtocol::INPUT_TURN_RATE)).isValid()) {
        heading_ -= computeMix(mix) * MAX_TURN_RATE * dt;
    }
    heading_ = fmodf(heading_, 360.0f);
    if(heading_ < 0) heading_ += 360.0f;
    float h = heading_;
    InputID look = protocol_->inputWithName(protocol_->pairedNodes()[0].addr, INPUT_NAME_DOME_ANGLE);
    if(look != INPUT_INVALID && fabsf(speed) < LOOK_MAX_SPEED) {
        h += constrain(computeMix(mgr.mixForInput(look)), -1.0f, 1.0f) * MAX_LOOK_ANGLE;
        if(h < 0) h += 360.0f;
    }
    heading = uint16_t(lroundf(h)) % 360;   // rounded: a centred stick (a hair below 0) is 0, not 359
}

static const SpheroProtocol::CommandV1 CMD_V1_ROLL = {0x02, 0x30};   // 4 bytes: speed, heading (16 bit, big endian), state (1 = go)

// BB-8: API v1 has no reverse, so reverse rolls towards the opposite heading. Heading 0 with a positive speed rolls
// it forward, head first, back light behind (tested on BB-8, 2026-12-10).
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

// Raw motors, [-1, 1] each. Standing still is sent once, not over and over: R2-D2 takes any motor command as
// driving and lowers its third leg again, so "two legs" wouldn't stay.
void SpheroTransmitter::sendRaw(float left, float right) {
    uint8_t l = uint8_t(fabs(left) * 255.0f), r = uint8_t(fabs(right) * 255.0f);
    bool still = l == 0 && r == 0;
    if(still && stillSent_) return;
    stillSent_ = still;
    uint8_t rawBuf[4] = {uint8_t(left > 0 ? 1 : left < 0 ? 2 : 0), l, uint8_t(right > 0 ? 1 : right < 0 ? 2 : 0), r};
    protocol_->transmitCommand(CMD_RAW, rawBuf, 4);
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

    // The third leg. Stance (a button): each press switches between two and three legs. R2-D2 also lowers it by
    // itself when it starts driving; R2-Q5 doesn't and falls over, so we lower it before driving and raise it
    // again after standing still a while -- unless the button lowered it. While the legs move: hold still.
    {
        unsigned long now = millis();
        auto setStance = [&](bool three) {
            uint8_t legs = three ? 0x01 : 0x02;
            protocol_->transmitCommand(CMD_232, &legs, 1);
            threeLegs_ = three;
            stanceChangeMs_ = now;
        };
        float stance = computeMix(mgr.mixForInput(SpheroProtocol::INPUT_STANCE));
        if(stance > 0.5f && lastStance_ <= 0.5f) {
            setStance(!threeLegs_);
            manualThreeLegs_ = threeLegs_;
        }
        lastStance_ = stance;

        if(protocol_->connectedModel() == SpheroProtocol::MODEL_R2Q5) {
            float turn = computeMix(mgr.mixForInput(SpheroProtocol::INPUT_TURN_RATE));
            bool moving = fabs(speed) > MOVING || fabs(turn) > MOVING;
            if(moving) lastMovingMs_ = now;
            if(moving && !threeLegs_) setStance(true);
            else if(!moving && threeLegs_ && !manualThreeLegs_ && now - lastMovingMs_ > TWO_LEGS_AFTER_MS) setStance(false);
        }
        if(stanceChangeMs_ != 0 && now - stanceChangeMs_ < STANCE_CHANGE_MS) {   // the legs are moving: don't drive
            sendRaw(0, 0);
            return true;
        }
    }

    if((mix = mgr.mixForInput(SpheroProtocol::INPUT_TURN_ANGLE)).isValid()) {
        // Turn Angle: the droid holds an absolute heading, [-1, 1] is +-180 degrees, left positive (the droid's
        // heading counts clockwise)
        float heading = -computeMix(mix) * 180.0f;
        if(heading < 0) heading += 360.0f;
        uint16_t h = uint16_t(heading) % 360;
        uint8_t moveBuf[4] = {uint8_t(fabs(speed) * 255.0f), uint8_t(h >> 8), uint8_t(h & 0xff), uint8_t(speed < 0 ? 1 : 0)};
        protocol_->transmitCommand(CMD_MOVE, moveBuf, 4);
    } else {
        // Turn Rate (or none): raw motors, mixed differentially like Droid Depot. Positive turns left.
        float turn = computeMix(mgr.mixForInput(SpheroProtocol::INPUT_TURN_RATE));
        sendRaw(constrain(speed - turn, -1.0f, 1.0f), constrain(speed + turn, -1.0f, 1.0f));
    }

    uint8_t emoteBuf[2];
    float emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_0)));
    if(emote > 0.5f && emote != lastEmote0_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 0;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote0_ = emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_1)));
    if(emote > 0.5f && emote != lastEmote1_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 1;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote1_ = emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_2)));
    if(emote > 0.5f && emote != lastEmote2_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 2;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote2_ = emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_3)));
    if(emote > 0.5f && emote != lastEmote3_) {
        emoteBuf[0] = 0; 
        emoteBuf[1] = 3;
        protocol_->transmitCommand(CMD_ANIM, emoteBuf, 2);
    }
    lastEmote3_ = emote;

    emote = computeMix(mgr.mixForInput(protocol_->inputWithName(addr, INPUT_NAME_EMOTE_4)));
    if(emote > 0.5f && emote != lastEmote4_) {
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