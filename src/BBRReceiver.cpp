#include "BBRReceiver.h"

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
