#if !defined(BBRDROIDDEPOTTRANSMITTER_H)
#define BBRDROIDDEPOTTRANSMITTER_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>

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
};
}; // rmt
}; // bb

#endif // BBR_HAS_BLE
#endif // BBRDROIDDEPOTTRANSMITTER_H