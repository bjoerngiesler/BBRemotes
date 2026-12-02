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

    //! Set the default speed / turn / dome mixes.
    static void setDefaultMixes(MixManager& mgr);

protected:
    bool sleep(bool onoff);

    void floatToBuf(float f, uint8_t* buf);

    float lastEmote0_, lastEmote1_, lastEmote2_, lastEmote3_, lastEmote4_;
    bool sleeping_;
    float turnAngle_, domeAngle_;
    static constexpr float MAX_DOME_ANGLE = 160.0f;   // what open-source Sphero libraries allow for R2-D2's head
};
}; // rmt
}; // bb

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // BBRSPHEROTRANSMITTER_H