#if !defined(BBRPARAMETERS_H)
#define BBRPARAMETERS_H

#include <string>
#include <vector>
#include <memory>
#include <functional>

#include "BBRTypes.h"

namespace bb {
namespace rmt {

/**
 * \defgroup parameters Parameters
 * @{
 *
 * Parameters are named, typed values of an app (a droid, a remote) that can be inspected and changed at
 * runtime -- from the console, from code, or over the network by a paired configurator (see
 * Protocol::retrieveParameters()). They belong to the app, not to a protocol: every protocol in a process
 * serves the same ParameterRegistry (by default ParameterRegistry::global()).
 *
 * Parameters live in named groups, e.g. "neck" or "drive", so long lists stay manageable:
 *
 *     ParameterGroup& neck = ParameterRegistry::global().group("neck");
 *     neck.add("pitchOffs", params_.neckPitchOffset).range(-20, 20).step(0.5).help("Neck pitch servo offset");
 *     neck.add("maxSpeed", maxSpeed).min(0);
 *     neck.addFloat("pidKp", [&]{ return pid.kp(); }, [&](float v){ pid.setKp(v); });   // computed parameter
 *
 * A parameter is unbounded unless min(), max() or range() is given. Values outside the bounds are rejected,
 * not clamped. Names are limited so that every query fits into one packet: group names to
 * MAX_GROUP_NAME_LEN, parameter names to MAX_PARAM_NAME_LEN characters. Up to 255 groups of 255 parameters.
 *
 * Values are saved and loaded by the registry (save(), load()) through storage functions the app provides,
 * one record set per group, matched by name -- so adding, removing or reordering parameters in a firmware
 * update keeps the other saved values. Saving is explicit; user interfaces save on "OK", not per change.
 */

static const uint8_t MAX_GROUP_NAME_LEN = 14;  //!< group name: one packet minus config header and group index
static const uint8_t MAX_PARAM_NAME_LEN = 13;  //!< parameter name: one packet minus header, group and index

//! Raw 32 bit parameter value as stored and transmitted: int32 for INT and BOOL (0/1), IEEE float for FLOAT.
union ParameterValue {
    int32_t i;
    float f;
    uint32_t raw;
};

class Parameter {
public:
    enum Type : uint8_t {
        TYPE_BOOL  = 0,
        TYPE_INT   = 1,
        TYPE_FLOAT = 2
    };
    //! Where a change came from, passed to the change callbacks.
    enum Source : uint8_t {
        SOURCE_LOCAL   = 0, //!< code or console
        SOURCE_NETWORK = 1  //!< a remote configurator (SET_PARAM_VALUE)
    };

    Parameter(const std::string& name, Type type,
              std::function<ParameterValue()> getter, std::function<void(ParameterValue)> setter);

    // Fluent configuration, e.g. group.add("x", x).range(-1, 1).step(0.1).help("...")
    Parameter& min(double v);
    Parameter& max(double v);
    Parameter& range(double lo, double hi) { return min(lo).max(hi); }
    Parameter& step(double v);            //!< increment for editing, e.g. on a remote's encoder
    Parameter& help(const std::string& h);
    Parameter& readOnly(bool ro = true);  //!< can't be set through set*() (code may still change the variable)
    Parameter& onChange(std::function<void(Parameter&, Source)> cb);

    const std::string& name() const { return name_; }
    Type type() const { return type_; }
    bool hasMin() const { return hasMin_; }
    bool hasMax() const { return hasMax_; }
    bool isReadOnly() const { return readOnly_; }
    const std::string& helpText() const { return help_; }
    ParameterValue minValue() const { return min_; }
    ParameterValue maxValue() const { return max_; }
    ParameterValue stepValue() const { return step_; }

    ParameterValue value() const { return getter_(); }
    float asFloat() const;
    int32_t asInt() const;
    bool asBool() const;

    //! Set from a number, converted to the parameter's type. Returns false (and changes nothing) if the
    //! parameter is read-only or the value is out of bounds. Calls the change callbacks on success.
    bool set(double v, Source source = SOURCE_LOCAL);
    //! Set from a raw value of the parameter's type, e.g. from the network. Same checks as set().
    bool setValue(ParameterValue v, Source source = SOURCE_LOCAL);
    //! Parse and set ("true"/"false"/"yes"/"no"/"1"/"0" for bools). Same checks as set().
    bool setFromString(const std::string& str, Source source = SOURCE_LOCAL);

    std::string valueString() const;
    //! "value [min..max]: help" (bounds and help only if present)
    std::string description() const;

    //! True if v lies within the bounds (for the parameter's type).
    bool inBounds(ParameterValue v) const;

    // For the registry: assign without checks and callbacks (loading), and the registry-wide callback.
    void assignSilently(ParameterValue v) { setter_(v); }
    void setRegistryCallback(std::function<void(Parameter&, Source)> cb) { registryCB_ = cb; }

    static ParameterValue fromDouble(Type type, double v);
    static double toDouble(Type type, ParameterValue v);

protected:
    std::string name_, help_;
    Type type_;
    std::function<ParameterValue()> getter_;
    std::function<void(ParameterValue)> setter_;
    bool hasMin_ = false, hasMax_ = false, readOnly_ = false;
    ParameterValue min_, max_, step_;
    std::function<void(Parameter&, Source)> changeCB_, registryCB_;
};

class ParameterRegistry;

class ParameterGroup {
public:
    ParameterGroup(const std::string& name, ParameterRegistry* registry): name_(name), registry_(registry) {}

    // Register a parameter bound to a variable. The variable must outlive the registry entry.
    Parameter& add(const std::string& name, bool& var);
    Parameter& add(const std::string& name, int& var);
    Parameter& add(const std::string& name, unsigned int& var);   //!< INT with min 0
    Parameter& add(const std::string& name, float& var);
    // Computed parameters: getter and setter instead of a variable. (Named per type: lambdas would make
    // overloads ambiguous, since a lambda returning float also converts to std::function<bool()>.)
    Parameter& addBool(const std::string& name, std::function<bool()> get, std::function<void(bool)> set);
    Parameter& addInt(const std::string& name, std::function<int32_t()> get, std::function<void(int32_t)> set);
    Parameter& addFloat(const std::string& name, std::function<float()> get, std::function<void(float)> set);

    const std::string& name() const { return name_; }
    uint8_t numParameters() const { return parameters_.size(); }
    Parameter* parameterAt(uint8_t index) { return index < parameters_.size() ? parameters_[index].get() : nullptr; }
    Parameter* find(const std::string& name);

protected:
    Parameter& addParameter(std::unique_ptr<Parameter> p);
    std::string name_;
    ParameterRegistry* registry_;
    std::vector<std::unique_ptr<Parameter>> parameters_;
};

class ParameterRegistry {
public:
    //! The registry apps normally use, and the default for every protocol.
    static ParameterRegistry& global();

    //! Get or create a group. Names longer than MAX_GROUP_NAME_LEN are rejected (error printed; returns a
    //! detached dummy group so registration code still runs, but nothing is registered).
    ParameterGroup& group(const std::string& name);
    uint8_t numGroups() const { return groups_.size(); }
    ParameterGroup* groupAt(uint8_t index) { return index < groups_.size() ? groups_[index].get() : nullptr; }
    ParameterGroup* findGroup(const std::string& name);
    Parameter* find(const std::string& group, const std::string& name);

    //! Called after every successful change of any parameter, with its source -- e.g. to save after
    //! changes from the network.
    void setChangeCallback(std::function<void(ParameterGroup&, Parameter&, Parameter::Source)> cb) { changeCB_ = cb; }
    void parameterChanged(ParameterGroup& g, Parameter& p, Parameter::Source s) { if(changeCB_) changeCB_(g, p, s); }

    /**
     * Storage. One item per group, keyed by group name (at most MAX_GROUP_NAME_LEN chars, so it can be used
     * directly e.g. as an NVS key). The write function stores `size` bytes; the read function fills at most
     * `maxSize` bytes and returns the number of bytes read, or -1 if nothing is stored for that group.
     */
    typedef std::function<bool(const std::string& group, const void* data, size_t size)> WriteFunction;
    typedef std::function<int(const std::string& group, void* data, size_t maxSize)> ReadFunction;
    void setStorageFunctions(ReadFunction read, WriteFunction write) { readFn_ = read; writeFn_ = write; }

    //! Save all groups. Returns false if there are no storage functions or a write fails.
    bool save();
    //! Load all groups. Values of parameters not found (by name and type) or out of bounds stay unchanged.
    //! Change callbacks are only called if `notify` is set (at boot, the objects behind them may not be ready).
    bool load(bool notify = false);

    //! Human-readable list of all groups and parameters, for consoles.
    std::string toString() const;

protected:
    std::vector<std::unique_ptr<ParameterGroup>> groups_;
    std::function<void(ParameterGroup&, Parameter&, Parameter::Source)> changeCB_;
    ReadFunction readFn_;
    WriteFunction writeFn_;
};

//! A parameter of another node, as retrieved over the network (Protocol::retrieveParameters()).
struct RemoteParameter {
    std::string name;
    Parameter::Type type = Parameter::TYPE_INT;
    bool hasMin = false, hasMax = false, readOnly = false;
    ParameterValue min, max, step, value;
    double asDouble() const { return Parameter::toDouble(type, value); }
};

struct RemoteParameterGroup {
    std::string name;
    std::vector<RemoteParameter> parameters;
};

/**
 * @}
 */

}; // rmt
}; // bb

#endif // BBRPARAMETERS_H
