#include "BBRReceiver.h"
#include <math.h>

using namespace bb;
using namespace bb::rmt;

static const std::string EMPTY = "";

uint8_t Receiver::numInputs(){
    return inputs_.size();
}

InputID Receiver::addInput(const std::string& name, std::function<void(float)> callback) {
    if(!isValidPackedName(name, MAX_INPUT_NAME_LEN)) { // must survive the trip to a configurator unchanged
        bb::rmt::printf("Error: input name \"%s\" must be 1..%d characters of [A-Za-z0-9_] -- not added\n", name.c_str(), MAX_INPUT_NAME_LEN);
        return INPUT_INVALID;
    }
    if(inputWithName(name) != INPUT_INVALID) return INPUT_INVALID; // was "return false", i.e. input ID 0
    if(inputs_.size() >= INPUT_INVALID) return INPUT_INVALID;      // IDs 0..254 only

    Input input;
    input.name = name;
    input.callback = callback;
    input.requiresNeutralToArm = isDriveInputName(name);
    inputs_.push_back(input);
    return inputs_.size()-1;
}

InputID Receiver::addInput(const std::string& name, float& var) {
    return addInput(name, [&var](float v) { var = v; });
}

InputID Receiver::addInput(const std::string& name, float& var, const AxisMix& defaultMix) {
    InputID input = addInput(name, var);
    if(input != INPUT_INVALID) setMix(input, defaultMix);
    return input;
}

InputID Receiver::addInput(const std::string& name, std::function<void(float)> callback, const AxisMix& defaultMix) {
    InputID input = addInput(name, callback);
    if(input != INPUT_INVALID) setMix(input, defaultMix);
    return input;
}

const std::string& Receiver::inputName(InputID input)
{
    if(input >= inputs_.size()) return EMPTY;
    return inputs_[input].name;
}

InputID Receiver::inputWithName(const std::string& name) {
    for(uint8_t i=0; i<inputs_.size(); i++) {
        if(inputs_[i].name == name) return i;
    }
    return INPUT_INVALID;
}

uint32_t Receiver::inputsHash() {
    std::string all;
    for(auto& in: inputs_) { all += in.name; all += '\n'; }
    return crc32((const uint8_t*)all.data(), all.size());
}

bool Receiver::setFailsafe(InputID input, float value) {
    if(input >= inputs_.size()) return false;
    inputs_[input].failsafeMode = FAILSAFE_VALUE;
    inputs_[input].failsafe = value;
    return true;
}

bool Receiver::setFailsafeHold(InputID input) {
    if(input >= inputs_.size()) return false;
    inputs_[input].failsafeMode = FAILSAFE_HOLD;
    return true;
}

bool Receiver::setFailsafeNeutral(InputID input) {
    if(input >= inputs_.size()) return false;
    inputs_[input].failsafeMode = FAILSAFE_NEUTRAL;
    return true;
}

bool Receiver::setRequiresNeutralToArm(InputID input, bool on) {
    if(input >= inputs_.size()) return false;
    inputs_[input].requiresNeutralToArm = on;
    return true;
}

bool Receiver::requiresNeutralToArm(InputID input) const {
    return input < inputs_.size() && inputs_[input].requiresNeutralToArm;
}

bool Receiver::isArmed(InputID input) const {
    if(input >= inputs_.size()) return false;
    return !inputs_[input].requiresNeutralToArm || inputs_[input].armed;
}

float Receiver::neutralValue(InputID input) const {
    if(input >= inputs_.size() || !hasMixForInput(input)) return 0;
    const AxisMix& mix = mixForInput(input);
    float a1 = mix.axis1 == AXIS_INVALID ? 0 : neutralAxisValue(mix.axis1);
    float a2 = mix.axis2 == AXIS_INVALID ? 0 : neutralAxisValue(mix.axis2);
    return mix.compute(a1, 0, 1, a2, 0, 1);
}

float Receiver::failsafeValue(InputID input) const {
    if(input >= inputs_.size()) return 0;
    if(inputs_[input].failsafeMode == FAILSAFE_VALUE) return inputs_[input].failsafe;
    return neutralValue(input);
}

void Receiver::failsafeInput(InputID input) {
    Input& inp = inputs_[input];
    inp.armed = false;
    if(inp.failsafeMode == FAILSAFE_HOLD) return;
    if(inp.failsafeMode == FAILSAFE_NEUTRAL && !hasMixForInput(input)) return; // never set by the library
    inp.callback(failsafeValue(input));
}

void Receiver::applyFailsafe() {
    for(InputID i=0; i<inputs_.size(); i++) failsafeInput(i);
    actions_.stopAll();
}

static bool isSecondaryAxis(AxisID a) { return a != AXIS_INVALID && a >= SECONDARY_ADD; }

void Receiver::applyFailsafeSecondary() {
    for(InputID i=0; i<inputs_.size(); i++) {
        if(!hasMixForInput(i)) continue;
        const AxisMix& mix = mixForInput(i);
        if(isSecondaryAxis(mix.axis1) || isSecondaryAxis(mix.axis2)) failsafeInput(i);
    }
}

void Receiver::disarm() {
    for(auto& inp: inputs_) inp.armed = false;
}

bool Receiver::deliver(InputID input, float value) {
    Input& inp = inputs_[input];
    if(inp.requiresNeutralToArm && !inp.armed) {
        float neutral = neutralValue(input);
        if(fabsf(value - neutral) > armingDeadband_) return false; // stays at its failsafe value
        inp.armed = true;
        bb::rmt::printf("Input \"%s\" armed\n", inp.name.c_str());
    }
    inp.callback(value);
    return true;
}

bool Receiver::setMix(InputID input, const AxisMix& mix) {
    bool changed = !hasMixForInput(input) || !(mixForInput(input) == mix);
    if(!MixManager::setMix(input, mix)) return false;
    // An armed drive input whose mix changes: stop it and wait for neutral with the new mix. (The new mix could
    // put it on an axis that is deflected right now, or turn it around.)
    if(changed && input < inputs_.size() && inputs_[input].requiresNeutralToArm && inputs_[input].armed) {
        failsafeInput(input);
        bb::rmt::printf("Input \"%s\": mix changed, disarmed until neutral\n", inputs_[input].name.c_str());
    }
    // A drive input whose mix isn't 0 at rest moves the droid with the sticks centered -- and keeps it moving
    // after a link loss, since the failsafe value is the mix's rest value. Accepted (the remote asked for it), but
    // loudly. Remotes and Monaco Deck ask before they send such a mix.
    if(input < inputs_.size() && inputs_[input].requiresNeutralToArm && mixMovesAtRest(mix, armingDeadband_)) {
        bb::rmt::printf("Warning: the mix for \"%s\" gives %.2f with the controls at rest -- the droid will move "
                        "with the sticks centered and on link loss\n", inputs_[input].name.c_str(), mix.restValue());
    }
    return true;
}

void Receiver::triggerEstop() {
    if(estopLatched_) return;
    estopLatched_ = true;
    bb::rmt::printf("E-STOP latched\n");
    applyFailsafe();
    if(estopCB_ != nullptr) estopCB_();
}

void Receiver::resetEstop() {
    if(!estopLatched_) return;
    estopLatched_ = false;
    disarm(); // the sticks must come back to neutral before the droid moves again
    bb::rmt::printf("E-STOP reset\n");
}
