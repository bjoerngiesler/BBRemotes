#if !defined(BBRDROIDDEPOTTRANSMITTER_H)
#define BBRDROIDDEPOTTRANSMITTER_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRTransmitter.h"
#include "BBRDroidDepotProtocol.h"

namespace bb {
namespace rmt {
class DroidDepotProtocol;

//! Droid Depot BLE Transmitter
class DroidDepotTransmitter: public TransmitterBase<DroidDepotProtocol> {
public:
    DroidDepotTransmitter(DroidDepotProtocol *proto);

    virtual bool canAddAxes() override { return true; }
    virtual bool transmit() override;

    //! Set the default speed / turn / dome mixes.
    static void setDefaultMixes(MixManager& mgr);

protected:
    float inputVals_[DroidDepotProtocol::NUM_INPUTS];
    bool soundPressed_[3] = {false, false, false};
    static constexpr float TURN_SCALE = 0.6f;     // the differential for turning (1.0 was uncontrollable)
    static constexpr uint8_t DOME_POWER = 0xf0;   // dome speed (0xa0 was too slow)
};
}; // rmt
}; // bb

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // BBRDROIDDEPOTTRANSMITTER_H