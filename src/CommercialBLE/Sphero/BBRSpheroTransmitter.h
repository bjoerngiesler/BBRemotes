#if !defined(BBRSPHEROTRANSMITTER_H)
#define BBRSPHEROTRANSMITTER_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRTransmitter.h"
#include <map>
#include <string>
#include "BBRSpheroProtocol.h"

namespace bb {
namespace rmt {

class SpheroProtocol;

//! Sphero BLE Transmitter
class SpheroTransmitter: public TransmitterBase<SpheroProtocol> {
public:
    SpheroTransmitter(SpheroProtocol* proto);

    virtual bool canAddAxes() override { return true; }

    virtual bool transmit() override;

    //! Set the default speed / turn / dome / emote mixes for the droid model.
    static void setDefaultMixes(MixManager& mgr, SpheroProtocol::Model model);

protected:
    bool transmitR2(const MixManager& mgr);         // R2-D2, R2-Q5
    bool transmitBallV1(const MixManager& mgr);     // BB-8
    bool transmitBallV2(const MixManager& mgr);     // BB-9E
    //! A button input (by name) went from released to pressed since the last call
    bool pressed(const MixManager& mgr, const char* input);
    void sendRaw(float left, float right);
    void handleLights(const MixManager& mgr);
    //! Ball class: speed [-1, 1] and the heading to roll towards, [0, 360), from the mixes
    void ballSpeedHeading(const MixManager& mgr, float& speed, uint16_t& heading);

    bool sleep(bool onoff);

    void floatToBuf(float f, uint8_t* buf);

    float lastEmote0_, lastEmote1_, lastEmote2_, lastEmote3_, lastEmote4_;
    bool sleeping_;
    float turnAngle_, domeAngle_;
    static constexpr float MAX_DOME_ANGLE = 160.0f;   // what open-source Sphero libraries allow for R2-D2's head

    float heading_;          // ball class: the heading it rolls towards, degrees, [0, 360)
    unsigned long lastMs_;   // ball class: last transmit, to integrate the turn rate
    static constexpr float MAX_TURN_RATE = 180.0f;    // ball class: degrees per second at full Turn Rate
    static constexpr float MAX_LOOK_ANGLE = 90.0f;    // ball class: Dome Angle 1 turns the standing droid this far
    static constexpr float LOOK_MAX_SPEED = 0.05f;    // ball class: below this speed it counts as standing (looks)

    std::map<std::string, float> lastButtons_;   // button inputs last time, for pressed()
    bool stillSent_;                 // R2 class: "motors off" sent, nothing since
    static constexpr float MOVING = 0.15f;   // R2-Q5: speed or turn above this lowers the third leg
    uint8_t colorIndex_;             // the next colour LightColor sets
    bool logicOn_, holoOn_, backOn_; // light states (as far as we know)
    bool threeLegs_;                 // R2 class: third leg down (we told it to)
    bool manualThreeLegs_;           // R2 class: ... by the Stance button (R2-Q5 then doesn't raise it by itself)
    float lastStance_;               // R2 class: the Stance input last time, for its rising edge
    unsigned long lastMovingMs_;     // R2-Q5: when it last had a speed or turn
    unsigned long stanceChangeMs_;   // R2 class: when we last changed the stance
    static constexpr unsigned long STANCE_CHANGE_MS = 1500;   // R2 class: how long the legs take to move (works on R2-Q5)
    static constexpr unsigned long TWO_LEGS_AFTER_MS = 3000;  // R2-Q5: standing still this long: back on two legs
};
}; // rmt
}; // bb

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // BBRSPHEROTRANSMITTER_H