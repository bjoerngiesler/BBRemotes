#if !defined(BBRDROIDDEPOTPROTOCOL_H)
#define BBRDROIDDEPOTPROTOCOL_H

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include <NimBLEDevice.h>

#include "../BBRBLEProtocol.h"

namespace bb {
namespace rmt {

//! Droid Depot BLE Protocol
class DroidDepotProtocol: public BLEProtocol {
public:
    DroidDepotProtocol();

    virtual ProtocolType protocolType() override { return DROIDDEPOT_BLE; }

    virtual uint8_t numTransmitterTypes() override;

    virtual Transmitter* createTransmitter(uint8_t transmitterType=0) override;
    virtual Receiver* createReceiver() override { return nullptr; }
    virtual Configurator* createConfigurator() { return nullptr; }

    virtual bool isAcceptableForDiscovery(const NimBLEAdvertisedDevice* advertisedDevice) override;
    virtual bool acceptsPairingRequests() override { return false; }

    virtual bool pairWith(const NodeDescription& node) override;

    bool transmitCommand( uint8_t *payload, uint8_t len);

    virtual uint8_t numInputs(const NodeAddr& addr) override;
    virtual const std::string& inputName(const NodeAddr& addr, InputID input) override;
    virtual InputID inputWithName(const NodeAddr& addr, const std::string& name) override;

    enum Inputs {
        INPUT_SPEED       = 0,
        INPUT_TURN        = 1,
        INPUT_DOME        = 2,
        INPUT_SOUND1      = 3,
        INPUT_SOUND2      = 4,
        INPUT_SOUND3      = 5,
        INPUT_ACCESSORY   = 6
    };
    static const uint8_t NUM_INPUTS = 7;

protected:
    virtual bool connect(const NodeAddr& addr) override;
    bool initialWrites();

    static const std::vector<std::string> inputNames;

    NimBLERemoteCharacteristic *pCharacteristic_;
}; // class DroidDepotProtocol
}; // namespace rmt
}; // namespace bb

#endif // BBR_HAS_BLE

#endif // #define BBRDROIDDEPOTPROTOCOL_H