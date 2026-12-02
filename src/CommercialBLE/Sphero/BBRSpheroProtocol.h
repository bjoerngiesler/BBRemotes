#if !defined(BBRSPHEROPROTOCOL_H)
#define BBRSPHEROPROTOCOL_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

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

    virtual bool isAcceptableForDiscovery(const std::string& name) override;
    virtual bool acceptsPairingRequests() override { return false; }

    virtual bool syncInputs(const NodeDescription& descr);

    // Sphero droids have a fixed set of inputs.
    virtual uint8_t numInputs(const NodeAddr& addr) override;
    virtual const std::string& inputName(const NodeAddr& addr, InputID input) override;
    virtual InputID inputWithName(const NodeAddr& addr, const std::string& name) override;

    //! byte1: flags (0x10 = has target ID), byte2: device ID, byte3: command ID; target: the processor, with flag 0x10
    struct Command {
        uint8_t byte1, byte2, byte3;
        uint8_t target = 0;
    };
    bool transmitCommand(const Command &cmd, uint8_t *payload, uint8_t len);
    //! Wake the droid up (true) or send it to sleep (false).
    bool setAwake(bool awake);

    //! Input IDs: the order of inputNames_ in BBRSpheroProtocol.cpp
    enum Inputs {
        INPUT_SPEED       = 0,
        INPUT_TURN_ANGLE  = 1,
        INPUT_TURN_RATE   = 2,
        INPUT_DOME_ANGLE  = 3,
        INPUT_DOME_RATE   = 4,
        INPUT_EMOTE_0     = 5,
        INPUT_EMOTE_1     = 6,
        INPUT_EMOTE_2     = 7,
        INPUT_EMOTE_3     = 8,
        INPUT_EMOTE_4     = 9
    };
    static const uint8_t NUM_INPUTS = 10;

protected:
    virtual bool connect(const NodeAddr& addr) override;
    bool initialWrites();

    int initialChar_, controlChar_;   // BLECentral characteristic handles, -1 = none
};
};
};

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // #define BBRSPHEROPROTOCOL_H