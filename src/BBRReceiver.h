#if !defined(BBRRECEIVER_H)
#define BBRRECEIVER_H

#include <string>
#include <vector>
#include <functional>

#include "BBRTypes.h"
#include "BBRMixManager.h"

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

    //! Set a callback to be called when all data has been processed by the framework (all floats set / callbacks called).
    virtual void setDataFinishedCallback(std::function<void(const NodeAddr&, uint8_t)> cb) { dataFinishedCB_ = cb; }

    //! Set a callback to be called with raw data as soon as it has been received (before being processed by the framework).
    virtual void setDataReceivedCallback(std::function<void(const NodeAddr&, uint8_t, const void*, uint8_t)> cb) { dataReceivedCB_ = cb; }

protected:
    struct Input {
        std::string name;
        std::function<void(float)> callback;
    };

    std::vector<Input> inputs_;
    std::function<void(const NodeAddr&, uint8_t, const void*, uint8_t)> dataReceivedCB_ = nullptr;
    std::function<void(const NodeAddr&,uint8_t)> dataFinishedCB_ = nullptr;
};

};
};

#endif // BBRRECEIVER_H