#if !defined(BBRSPHEROPROTOCOL_H)
#define BBRSPHEROPROTOCOL_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "../BBRBLEProtocol.h"

namespace bb {
namespace rmt {

/**
 * Sphero BLE Protocol: one protocol for Sphero's droids, which speak two different protocols. Which droid it is
 * comes from its advertised name:
 *
 * - R2-D2 ("D2-xxxx"): Sphero's newer protocol (API v2). Speed, turn (absolute heading or raw motors), dome
 *   angle, animations.
 * - BB-8 ("BB-xxxx"): Sphero's original protocol (API v1), as on the Sphero ball. Speed and turn (absolute heading
 *   or a turn rate integrated into one): BB-8 only rolls in a direction. Its body lights up blue when connected,
 *   the back LED shows where its rear is.
 *
 * The inputs and default mixes depend on the droid; the input IDs are the same where both have the input.
 */
class SpheroProtocol: public BLEProtocol {
public:
    enum Model {
        MODEL_R2D2,   //!< API v2, "D2-xxxx"
        MODEL_BB8     //!< API v1, "BB-xxxx"
    };
    //! The droid model from an advertised name. Unknown names: R2-D2.
    static Model modelForName(const std::string& name);
    //! The model of a paired or discovered droid. Unknown addresses: R2-D2.
    Model model(const NodeAddr& addr);
    //! The model of the droid we're connected to (or connected to last).
    Model connectedModel() { return connectedModel_; }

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
    //! R2-D2 (API v2) command
    bool transmitCommand(const Command &cmd, uint8_t *payload, uint8_t len);

    //! BB-8 (API v1) command: device ID, command ID
    struct CommandV1 {
        uint8_t did, cid;
    };
    bool transmitCommandV1(const CommandV1& cmd, const uint8_t *payload, uint8_t len);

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
    static const uint8_t NUM_INPUTS = 10;   // R2-D2's; BB-8 has the first three

protected:
    virtual bool connect(const NodeAddr& addr) override;
    bool connectR2D2();
    bool connectBB8();
    bool initialWrites();
    const std::vector<std::string>& inputNames(const NodeAddr& addr);

    Model connectedModel_;
    int initialChar_, controlChar_;   // BLECentral characteristic handles, -1 = none
};
};
};

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // #define BBRSPHEROPROTOCOL_H