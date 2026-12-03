#if !defined(BBRSPHEROTRANSMITTER_H)
#define BBRSPHEROTRANSMITTER_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRTransmitter.h"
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
};
}; // rmt
}; // bb

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // BBRSPHEROTRANSMITTER_H