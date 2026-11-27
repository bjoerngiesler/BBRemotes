#if !defined(BBRSPHEROTRANSMITTER_H)
#define BBRSPHEROTRANSMITTER_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>

#include "BBRTransmitter.h"

namespace bb {
namespace rmt {

class SpheroProtocol;

//! Sphero BLE Transmitter
class SpheroTransmitter: public TransmitterBase<SpheroProtocol> {
public:
    SpheroTransmitter(SpheroProtocol* proto);

    virtual bool canAddAxes() override { return true; }

    virtual bool transmit() override;

protected:
    bool sleep(bool onoff);

    void floatToBuf(float f, uint8_t* buf);

    float lastEmote0_, lastEmote1_, lastEmote2_, lastEmote3_, lastEmote4_;
    bool sleeping_;
    float turnAngle_, domeAngle_;
};
}; // rmt
}; // bb

#endif // BBR_HAS_BLE
#endif // BBRSPHEROTRANSMITTER_H