#include "BBRTelemetry.h"
#include "BBRParameters.h"
#include "BBRUtils.h"
#include <cmath>

using namespace bb;
using namespace bb::rmt;

const char* bb::rmt::telemetryUnitName(TelemetryUnit unit) {
    static const char* names[] = {"", "rad", "rad/s", "deg", "deg/s", "m", "m/s", "m/s2", "mm", "mm/s", "A", "V", "W", "Nm",
                                  "%", "PWM", "ms", "Hz", "C"};
    return unit < TELEM_UNIT_COUNT ? names[unit] : "?";
}

int16_t TelemetryChannel::encoded() const {
    float v = value() / scale_;
    if(std::isnan(v)) return 0;
    if(v > 32767) return 32767;
    if(v < -32768) return -32768;
    return (int16_t)lroundf(v);
}

TelemetryGroup& TelemetryGroup::add(const std::string& name, TelemetryUnit unit, float scale, std::function<float()> getter) {
    if(!isValidPackedName(name, MAX_PARAM_NAME_LEN) || scale == 0 || channels_.size() >= 255) {
        bb::rmt::printf("Error: telemetry channel \"%s\" must be 1..%d characters of [A-Za-z0-9_] with a scale != 0 -- not added\n",
                        name.c_str(), MAX_PARAM_NAME_LEN);
        return *this;
    }
    channels_.emplace_back(new TelemetryChannel(name, unit, scale, getter));
    return *this;
}

TelemetryRegistry& TelemetryRegistry::global() {
    static TelemetryRegistry registry;
    return registry;
}

TelemetryGroup& TelemetryRegistry::group(const std::string& name) {
    for(auto& g: groups_) if(g->name() == name) return *g;
    if(!isValidPackedName(name, MAX_GROUP_NAME_LEN) || groups_.size() >= 255) {
        bb::rmt::printf("Error: telemetry group \"%s\" must be 1..%d characters of [A-Za-z0-9_] -- not created\n", name.c_str(), MAX_GROUP_NAME_LEN);
        static TelemetryGroup dummy("invalid");
        return dummy;
    }
    groups_.emplace_back(new TelemetryGroup(name));
    return *groups_.back();
}

unsigned TelemetryRegistry::numChannels() const {
    unsigned n = 0;
    for(auto& g: groups_) n += g->numChannels();
    return n;
}

TelemetryChannel* TelemetryRegistry::channelInStream(unsigned index) {
    for(auto& g: groups_) {
        if(index < g->numChannels()) return g->channelAt(index);
        index -= g->numChannels();
    }
    return nullptr;
}

int TelemetryRegistry::streamIndex(uint8_t group, uint8_t channel) const {
    if(group >= groups_.size() || channel >= groups_[group]->numChannels()) return -1;
    int n = 0;
    for(uint8_t g = 0; g < group; g++) n += groups_[g]->numChannels();
    return n + channel;
}
