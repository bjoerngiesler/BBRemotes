#if !defined(BBRSPHEROPROTOCOL_H)
#define BBRSPHEROPROTOCOL_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include <NimBLEDevice.h>
#include "../BBRBLEProtocol.h"

namespace bb {
namespace rmt {

//! Sphero BLE Protocol
class SpheroProtocol: public BLEProtocol {
public:
    SpheroProtocol();

    virtual ProtocolType protocolType() override { return SPHERO_BLE; }

    virtual uint8_t numTransmitterTypes() override;
    virtual Transmitter* createTransmitter(uint8_t transmitterType=0) override;
    virtual Receiver* createReceiver() override { return nullptr; }

    virtual bool pairWith(const NodeDescription& descr) override;

    virtual bool isAcceptableForDiscovery(const NimBLEAdvertisedDevice* advertisedDevice) override;
    virtual bool acceptsPairingRequests() override { return false; }

    virtual bool syncInputs(const NodeDescription& descr);

    // Sphero droids have a fixed set of inputs.
    virtual uint8_t numInputs(const NodeAddr& addr) override;
    virtual const std::string& inputName(const NodeAddr& addr, InputID input) override;
    virtual InputID inputWithName(const NodeAddr& addr, const std::string& name) override;

    struct Command {
        uint8_t byte1, byte2, byte3;
    };
    bool transmitCommand(const Command &cmd, uint8_t *payload, uint8_t len);
    //! Wake the droid up (true) or send it to sleep (false).
    bool setAwake(bool awake);

protected:
    virtual bool connect(const NodeAddr& addr) override;
    bool initialWrites();

    NimBLERemoteCharacteristic *pInitialChar_, *pControlChar_;
};
};
};

#endif // BBR_HAS_BLE
#endif // #define BBRSPHEROPROTOCOL_H