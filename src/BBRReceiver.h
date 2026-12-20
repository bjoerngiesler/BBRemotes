#if !defined(BBRRECEIVER_H)
#define BBRRECEIVER_H

#include <string>
#include <vector>
#include <functional>

#include "BBRTypes.h"
#include "BBRMixManager.h"
#include "BBRActions.h"

namespace bb {
namespace rmt {

//! Receiver superclass. Not instantiated directly but returned by the protocol's `getReceiver()` method.
class Receiver: public MixManager {
public:
    virtual ~Receiver() override {}

    /** \defgroup input_handling Input handling
     * @{
     * 
     * An **input** is the concept that BBRemotes uses for the representation of what a robot or droid can do.
     * Examples for inputs are: Forward speed, turn rate, or some servo angle. An input is computed from one or two
     * on-the wire **axes** by the methods in `MixManager`.
     * 
     * Inputs have unique names, meaning no two inputs can have the same name. The library sets input values (after computing them) 
     * either by directly setting a float variable, or calling a callback with the value as an argument.
     * 
     * Inputs are identified by the `InputID` data type, which is just an `uint8_t`. The value of 255, or `INPUT_INVALID`,
     * is reserved for error handling or cases in which no input ID is given.
     * */
    
    //! Add an input, directly setting a float. Names: up to MAX_INPUT_NAME_LEN characters of [A-Za-z0-9_]. Returns input id if OK, INPUT_INVALID if the name is invalid, an input with the given name exists, or there are too many inputs.
    virtual InputID addInput(const std::string& name, float& variable);
    //! Add an input, calling a callback. Returns input id if OK, INPUT_INVALID if an input for the given name / id exists.
    virtual InputID addInput(const std::string& name, std::function<void(float)> callback);
    /** Add an input with a default mix. `defaultMix` can be just an axis, e.g. `addInput("speed", speed, AXIS_JOY_V)`,
     *  which mixes it with INTERP_LIN_CENTERED; or `{AXIS_BTN1, INTERP_LIN_POSITIVE}`; or a full two-axis AxisMix.
     *  Call before `Protocol::restore()`, so that mixes stored on the droid replace the defaults. Same return values. */
    InputID addInput(const std::string& name, float& variable, const AxisMix& defaultMix);
    //! Add an input with a callback and a default mix; see above.
    InputID addInput(const std::string& name, std::function<void(float)> callback, const AxisMix& defaultMix);
    //! Returns the name for the given ID.
    virtual const std::string& inputName(InputID input);
    //! Returns the ID for the given name, or INPUT_INVALID .
    virtual InputID inputWithName(const std::string& name);
    //! Returns the number of inputs.
    virtual uint8_t numInputs();
    //! CRC32 of the input names in order. Stored with the mixes: they are only restored onto the same inputs.
    uint32_t inputsHash();

    /**
     * @}
     */

    /**
     * Actions: what the droid can do besides driving -- doors, arms, routines (see BBRActions.h):
     *
     *     receiver->actions().group("Doors").addToggle("Utility", [](bool open) { ... });
     *
     * Paired remotes list them; only the active transmitter can perform them, while the link is up and the E-stop
     * isn't latched.
     */
    ActionRegistry& actions() { return actions_; }

    /** \defgroup failsafe Failsafe and arming
     * @{
     *
     * **Failsafe.** When the protocol's comm timeout fires (see Protocol::setCommTimeoutWatchdog()), the library
     * first sets every input to its failsafe value -- `float&` inputs are written, callback inputs are called once
     * with the value -- and then calls the watchdog callback. The default failsafe value is **neutral**: the
     * input's mix evaluated with all axes centered and all buttons released (see neutralAxisValue()). Inputs
     * without a mix are left alone.
     *
     * **Arming.** An input that requires neutral to arm ignores the transmitter after boot, after a timeout and
     * after a transmitter was paired, until a control packet arrives in which its mixed value is neutral (within
     * the arming deadband). Only then does it follow the transmitter again. So a droid never starts moving
     * because a stick was already deflected when the link came up. On by default for the drive inputs
     * (INPUT_NAME_SPEED, INPUT_NAME_TURN_RATE, INPUT_NAME_X, INPUT_NAME_Y, INPUT_NAME_SPEEDY, INPUT_NAME_DOME_RATE),
     * off for all others.
     */

    //! Failsafe value of an input: a fixed value instead of neutral. Returns false for an invalid input.
    bool setFailsafe(InputID input, float value);
    //! Failsafe: keep the input's last value on a timeout (e.g. for a dome angle or lights).
    bool setFailsafeHold(InputID input);
    //! Failsafe: neutral (the default).
    bool setFailsafeNeutral(InputID input);
    //! Whether the input must see a neutral value before it follows the transmitter (after boot, timeout, pairing).
    bool setRequiresNeutralToArm(InputID input, bool on);
    bool requiresNeutralToArm(InputID input) const;
    //! True if the input currently follows the transmitter (always true for inputs that don't require arming).
    bool isArmed(InputID input) const;
    //! Largest distance from the neutral value that still counts as neutral for arming. Default 0.05.
    void setArmingDeadband(float deadband) { armingDeadband_ = deadband; }
    float armingDeadband() const { return armingDeadband_; }

    //! The input's neutral value: its mix evaluated at neutral axis values. 0 for inputs without a mix.
    float neutralValue(InputID input) const;
    //! The value the input gets on a timeout (its fixed failsafe value or neutral). Undefined for hold inputs.
    float failsafeValue(InputID input) const;

    //! Sets the mix; warns if it's a drive input's mix that isn't 0 at rest (see mixMovesAtRest()). If the mix of
    //! an armed input that requires arming changes, the input goes to its failsafe value and must see neutral
    //! with the new mix before it follows again (a new mix could map it to an axis that is deflected right now).
    virtual bool setMix(InputID input, const AxisMix& mix) override;

    /**
     * Emergency stop. A transmitter's E-stop bit latches: the inputs go to their failsafe values, the callback
     * is called once, and control packets are ignored until resetEstop() -- from the droid's code, or from a
     * remote if setRemoteEstopReset(true). After a reset the drive inputs must see neutral again to arm.
     */
    void setEstopCallback(std::function<void()> cb) { estopCB_ = cb; }
    bool estopLatched() const { return estopLatched_; }
    virtual void triggerEstop();
    virtual void resetEstop();
    //! Allow paired transmitters and configurators to reset the E-stop (CONFIG_RESET_ESTOP). Default: no.
    void setRemoteEstopReset(bool allowed) { remoteEstopReset_ = allowed; }
    bool remoteEstopReset() const { return remoteEstopReset_; }

    //! Called by the protocol on a comm timeout: sets all inputs to their failsafe values, disarms them and stops
    //! the actions that are being held.
    virtual void applyFailsafe();
    //! Called by the protocol when secondary control packets stop while primary ones keep coming: the same for
    //! the inputs whose mix uses a secondary axis (SECONDARY_ADD and up) only.
    virtual void applyFailsafeSecondary();
    //! Disarms all inputs that require neutral to arm (called on a timeout and when a transmitter was paired).
    virtual void disarm();

    /**
     * @}
     */

    //! Set a callback to be called when all data has been processed by the framework (all floats set / callbacks called).
    virtual void setDataFinishedCallback(std::function<void(const NodeAddr&, uint8_t)> cb) { dataFinishedCB_ = cb; }

    //! Set a callback to be called with raw data as soon as it has been received (before being processed by the framework).
    virtual void setDataReceivedCallback(std::function<void(const NodeAddr&, uint8_t, const void*, uint8_t)> cb) { dataReceivedCB_ = cb; }

protected:
    enum FailsafeMode { FAILSAFE_NEUTRAL, FAILSAFE_VALUE, FAILSAFE_HOLD };
    struct Input {
        std::string name;
        std::function<void(float)> callback;
        FailsafeMode failsafeMode = FAILSAFE_NEUTRAL;
        float failsafe = 0;
        bool requiresNeutralToArm = false;
        bool armed = false;
    };

    //! Value of an axis with the stick centered / the button released, in UNIT_UNITY (0..1). The default: 0.5,
    //! i.e. centered. Protocols with buttons override this (Monaco: 1-bit axes are buttons, neutral 0).
    virtual float neutralAxisValue(AxisID axis) const { return 0.5f; }
    //! Feeds a freshly computed value to an input, honouring arming: returns false (and doesn't call the input)
    //! while the input is disarmed and the value isn't neutral. Arms the input once it is.
    bool deliver(InputID input, float value);
    //! One input to its failsafe value (unless hold, or neutral without a mix) and disarmed.
    void failsafeInput(InputID input);

    float armingDeadband_ = 0.05f;
    bool estopLatched_ = false, remoteEstopReset_ = false;
    std::function<void()> estopCB_ = nullptr;

    std::vector<Input> inputs_;
    ActionRegistry actions_;
    std::function<void(const NodeAddr&, uint8_t, const void*, uint8_t)> dataReceivedCB_ = nullptr;
    std::function<void(const NodeAddr&,uint8_t)> dataFinishedCB_ = nullptr;
};

};
};

#endif // BBRRECEIVER_H