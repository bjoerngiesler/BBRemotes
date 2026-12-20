#if !defined(BBRSPHEROPROTOCOL_H)
#define BBRSPHEROPROTOCOL_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "../BBRBLEProtocol.h"

namespace bb {
namespace rmt {

/**
 * Sphero BLE Protocol: one protocol for Sphero's Star Wars droids. Which droid it is comes from its advertised
 * name. Two things depend on it, independently:
 *
 * - The class -- what the droid can do, so its inputs and default mixes:
 *   R2 class (R2-D2, R2-Q5): speed, turn (absolute heading or raw motors), dome angle, animations, stance (two or
 *   three legs; R2-Q5 also lowers the third leg by itself before driving).
 *   Ball class (BB-8, BB-9E): speed and turn (absolute heading, or a turn rate integrated into one): a ball droid
 *   only rolls towards a heading. It turns on the spot at speed 0. Its head has no motor (magnets hold it on the
 *   drive unit inside), so Dome Angle "looks around": standing still, the droid turns by up to +-90 degrees off its
 *   heading, head and all, and back when the input returns to 0; while rolling it does nothing.
 * - The protocol on the wire: Sphero's newer API v2 (R2-D2, R2-Q5, BB-9E), or the original API v1 (BB-8, as on
 *   the Sphero ball).
 *
 * | Name      | Droid  | Class | API |
 * |-----------|--------|-------|-----|
 * | "D2-xxxx" | R2-D2  | R2    | v2  |
 * | "Q5-xxxx" | R2-Q5  | R2    | v2  |
 * | "GB-xxxx" | BB-9E  | Ball  | v2  |
 * | "BB-xxxx" | BB-8   | Ball  | v1  |
 *
 * The input IDs are the same in both classes where both have the input, except Dome Angle (ball class: the last
 * one; look it up by name).
 */
class SpheroProtocol: public BLEProtocol {
public:
    enum Model {
        MODEL_R2D2,   //!< "D2-xxxx"
        MODEL_R2Q5,   //!< "Q5-xxxx"
        MODEL_BB9E,   //!< "GB-xxxx"
        MODEL_BB8,    //!< "BB-xxxx"
        MODEL_UNKNOWN
    };
    //! The droid model from an advertised name.
    static Model modelForName(const std::string& name);
    //! "R2-D2", "R2-Q5", "BB-9E", "BB-8"; "" for MODEL_UNKNOWN
    static const char* modelDisplayName(Model m);
    //! A ball droid (BB-8, BB-9E), as opposed to an R2 class one (R2-D2, R2-Q5)
    static bool isBall(Model m) { return m == MODEL_BB8 || m == MODEL_BB9E; }
    //! Speaks Sphero's original API v1 (BB-8), as opposed to API v2 (the others)
    static bool isAPIv1(Model m) { return m == MODEL_BB8; }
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

    //! The model from the advertised name, without asking the droid: R2 class "R2", differential; ball class
    //! "BB8", balancing on two axes. The variant is the droid's name ("R2-Q5"): it shares the model, in its colours.
    virtual bool retrieveModel(const NodeDescription& node, uint8_t& droidType, std::string& modelName) override;
    virtual std::string modelVariant(const NodeAddr& addr) override { return modelDisplayName(model(addr)); }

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

    //! What the droid says about its battery (asked on connecting; BB-8 also tells changes by itself)
    enum BatteryState { BATTERY_UNKNOWN, BATTERY_CHARGING, BATTERY_OK, BATTERY_LOW, BATTERY_CRITICAL };
    BatteryState batteryState() { return batteryState_; }
    static const char* batteryStateName(BatteryState s);
    //! Battery voltage as the droid reports it, 0 if unknown
    float batteryVoltage() { return batteryVoltage_; }
    //! BB-8 (API v1) only, asked with the battery state; -1 / 0 if unknown. How often the battery was charged, the
    //! time since the last charge, and the droid's own limits: below lowLimit it reports "low", below
    //! criticalLimit "critical" (and BB-8 goes to sleep).
    int chargeCount() { return chargeCount_; }
    long secondsSinceCharge() { return secondsSinceCharge_; }
    float lowLimit() { return lowLimit_; }
    float criticalLimit() { return criticalLimit_; }
    //! All of it in one line, e.g. "critical, 7.70 V (its limits: low 7.00 V, critical 6.50 V), 57 charges, last 1.2 h ago"
    std::string batteryDescription();
    //! The droid said it is going to sleep (BB-8 does that right away with a critical battery) and hasn't
    //! answered since
    bool droidAsleep() { return asleep_; }
    //! Handles the droid's answers and messages received so far, and passes what it knows about the battery on as
    //! telemetry (telemetryReceived(), about once a second while connected): voltage, and the state as the
    //! battery status (low: degraded, critical: error; asleep: at least degraded). The rest of the telemetry
    //! stays empty. The transmitter calls it on every transmit.
    void pollAnswers();
    //! Asks the droid for its battery state and waits up to `timeoutMs` for the answer.
    bool queryBattery(unsigned long timeoutMs = 1000);
    //! Asks again without waiting: the answer comes in through pollAnswers(). pollAnswers() does this by itself
    //! every BATTERY_POLL_MS while connected, so the voltage stays current while driving.
    void requestBattery();
    static const unsigned long BATTERY_POLL_MS = 30000;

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
        INPUT_EMOTE_4     = 9,
        INPUT_STANCE      = 10    //!< R2 class: a press switches between two and three legs
    };
    static const uint8_t NUM_INPUTS = 11;   // the R2 class's without the light inputs; the ball class has the first three
    static constexpr const char* INPUT_NAME_STANCE = "Stance";
    //! Light buttons (looked up by name: their IDs differ between the classes). A press each:
    static constexpr const char* INPUT_NAME_LIGHT_COLOR = "LightColor";   //!< next colour: R2 front and back lights, BB-8 body, BB-9E
    static constexpr const char* INPUT_NAME_LIGHT_LOGIC = "LightLogic";   //!< R2 class: logic displays on / off
    static constexpr const char* INPUT_NAME_LIGHT_HOLO  = "LightHolo";    //!< R2 class: holoprojector on / off
    static constexpr const char* INPUT_NAME_LIGHT_BACK  = "LightBack";    //!< BB-8: back light on / off

protected:
    virtual bool connect(const NodeAddr& addr) override;
    bool connectAPIv2(const NodeAddr& addr);
    bool connectAPIv1();
    bool initialWrites();
    void parseAnswersV1();
    void parseAnswersV2();
    const std::vector<std::string>& inputNames(const NodeAddr& addr);

    Model connectedModel_;
    int initialChar_, controlChar_;   // BLECentral characteristic handles, -1 = none
    int answerChar_;                  // where the droid's answers come from: API v2 the control characteristic
    std::vector<uint8_t> rxBuf_;      // answer bytes not parsed yet
    BatteryState batteryState_;
    float batteryVoltage_;
    bool asleep_;
    int powerQuerySeq_;               // API v1: the sequence number of the power state query, -1 = none
    int tripQuerySeq_;                // API v1: the same for the voltage trip points
    unsigned long batteryAskedMs_;    // when we last asked (queryBattery() or requestBattery())
    int chargeCount_;
    long secondsSinceCharge_;
    float lowLimit_, criticalLimit_;
    void resetBattery();
    void sendBatteryTelemetry();
    unsigned long telemetryMs_ = 0;   // when the battery telemetry last went out
    std::string loggedBattery_;       // the battery description last logged
};
};
};

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // #define BBRSPHEROPROTOCOL_H