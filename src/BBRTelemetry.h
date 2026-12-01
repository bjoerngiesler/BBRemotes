#if !defined(BBRTELEMETRY_H)
#define BBRTELEMETRY_H

#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "BBRTypes.h"

namespace bb {
namespace rmt {

/**
 * \defgroup telemetry Extended telemetry
 * @{
 *
 * Next to the base telemetry every droid sends (state packet: speed over ground, IMU pitch/roll/heading, status,
 * battery -- see Telemetry), a droid can declare telemetry channels: named values at joint level, e.g. a wheel's
 * angle, the neck position, a motor's current. A configurator queries the channel list once (names, units,
 * scales) and subscribes to a stream at a rate; the droid then sends frames of all channels, several packets per
 * frame (see MTelemetryPacket). Meant for transports with bandwidth to spare (ESP-NOW, UDP, serial) -- not for
 * XBee, where the base telemetry stays the only telemetry.
 *
 *     TelemetryGroup& drive = TelemetryRegistry::global().group("drive");
 *     drive.add("wheelL_ang", TELEM_UNIT_RAD, 0.001f, [&]{ return encL.angle(); });
 *
 * Names as for parameters: [A-Za-z0-9_], groups up to 18, channels up to 17 characters (MAX_GROUP_NAME_LEN /
 * MAX_PARAM_NAME_LEN). A channel's value travels as a 16 bit integer: value / scale, clamped -- choose the
 * scale for the range (0.001 rad gives +-32.7 rad, 0.001 m/s gives +-32.7 m/s). The stream order is the
 * registration order: group by group, channel by channel.
 */

//! Units of telemetry channels (a byte on the wire)
enum TelemetryUnit : uint8_t {
    TELEM_UNIT_NONE = 0, TELEM_UNIT_RAD, TELEM_UNIT_RAD_S, TELEM_UNIT_DEG, TELEM_UNIT_DEG_S, TELEM_UNIT_M, TELEM_UNIT_M_S,
    TELEM_UNIT_M_S2, TELEM_UNIT_MM, TELEM_UNIT_MM_S, TELEM_UNIT_A, TELEM_UNIT_V, TELEM_UNIT_W, TELEM_UNIT_NM,
    TELEM_UNIT_PERCENT, TELEM_UNIT_PWM, TELEM_UNIT_MS, TELEM_UNIT_HZ, TELEM_UNIT_C,
    TELEM_UNIT_COUNT
};
const char* telemetryUnitName(TelemetryUnit unit);

class TelemetryChannel {
public:
    TelemetryChannel(const std::string& name, TelemetryUnit unit, float scale, std::function<float()> getter):
        name_(name), unit_(unit), scale_(scale), getter_(getter) {}
    const std::string& name() const { return name_; }
    TelemetryUnit unit() const { return unit_; }
    float scale() const { return scale_; }
    float value() const { return getter_ ? getter_() : 0.0f; }
    //! The value as sent: value / scale, rounded and clamped to int16
    int16_t encoded() const;
private:
    std::string name_;
    TelemetryUnit unit_;
    float scale_;
    std::function<float()> getter_;
};

class TelemetryGroup {
public:
    explicit TelemetryGroup(const std::string& name): name_(name) {}
    //! Adds a channel. Invalid names or a zero scale are rejected (error printed, nothing added).
    TelemetryGroup& add(const std::string& name, TelemetryUnit unit, float scale, std::function<float()> getter);
    const std::string& name() const { return name_; }
    uint8_t numChannels() const { return channels_.size(); }
    TelemetryChannel* channelAt(uint8_t index) { return index < channels_.size() ? channels_[index].get() : nullptr; }
private:
    std::string name_;
    std::vector<std::unique_ptr<TelemetryChannel>> channels_;
};

class TelemetryRegistry {
public:
    //! The registry apps normally use, and the default for every protocol.
    static TelemetryRegistry& global();
    //! Get or create a group (invalid names: error printed, a detached dummy group returned).
    TelemetryGroup& group(const std::string& name);
    uint8_t numGroups() const { return groups_.size(); }
    TelemetryGroup* groupAt(uint8_t index) { return index < groups_.size() ? groups_[index].get() : nullptr; }
    //! All channels in stream order
    unsigned numChannels() const;
    TelemetryChannel* channelInStream(unsigned index);
    //! Stream index of group/channel, or -1
    int streamIndex(uint8_t group, uint8_t channel) const;
private:
    std::vector<std::unique_ptr<TelemetryGroup>> groups_;
};

//! A channel as a configurator sees it (Protocol::retrieveTelemetryChannels())
struct RemoteTelemetryChannel {
    std::string group, name;     //!< full name: group + "." + name
    TelemetryUnit unit = TELEM_UNIT_NONE;
    float scale = 1;
    unsigned streamIndex = 0;    //!< position in the frames
};

//! One frame of a telemetry stream, as received (Protocol::setTelemetryFrameCallback())
struct TelemetryFrame {
    uint16_t timestamp = 0;      //!< sender's clock, ms, wraps every 65.5 s
    uint8_t frame = 0;           //!< frame counter, wraps
    std::vector<int16_t> raw;    //!< encoded values in stream order (multiply by the channel's scale)
    uint16_t receivedParts = 0;  //!< bit n: packet n of the frame arrived
    uint8_t parts = 0;           //!< packets per frame
    bool complete() const { return parts > 0 && receivedParts == (uint16_t)((1u << parts) - 1); }
};

/** @} */

}; // rmt
}; // bb

#endif // BBRTELEMETRY_H
