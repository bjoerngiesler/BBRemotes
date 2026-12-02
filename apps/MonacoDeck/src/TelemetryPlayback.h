// TelemetryPlayback: a jitter buffer for telemetry, so an animated model moves smoothly although frames come at
// 10-100 Hz and the radio (Wi-Fi power save, XBee) delivers them in bunches.
//
// Frames go in with the sender's timestamp (ms) and the local arrival time. Playback runs on the sender's clock,
// shifted by the smallest transit seen recently (the least-delayed frame defines "now") plus an adaptive delay
// that covers the arrival jitter and one frame period; sample() interpolates linearly between the two frames
// around the playback time. Values with a wrap period (angles that jump from +pi to -pi, headings 359 -> 0) are
// interpolated the short way round. Without a sender clock (base telemetry), pass the arrival time as the timestamp:
// the buffer then just interpolates with one period's delay.
#pragma once

#include <cstdint>
#include <deque>
#include <vector>

class TelemetryPlayback {
public:
    //! Wrap period per value (0: none), e.g. 2*pi for an angle in rad. Clears the buffer.
    void setWraps(const std::vector<float>& wraps);
    //! A frame: the sender's timestamp (16 bits, wraps; unwrapped here), arrival time (local ms), values
    void push(uint16_t timestamp, unsigned long arrivalMs, const std::vector<float>& values);
    //! Same with a full-width timestamp (e.g. the arrival time itself)
    void pushFull(int64_t timestamp, unsigned long arrivalMs, const std::vector<float>& values);
    //! A frame from a sender without a clock that sends at a steady rate (base telemetry): a regular sender clock
    //! is rebuilt from the arrivals (period and phase tracked slowly, lost frames skipped), so the arrival jitter
    //! shows up as jitter and gets covered by the delay, instead of going straight into the motion
    void pushRegular(unsigned long arrivalMs, const std::vector<float>& values);
    //! Values at local time nowMs; false while empty
    bool sample(unsigned long nowMs, std::vector<float>& out);
    void clear();
    float delayMs() const { return delay_; }        // current playback delay behind the least-delayed frame

private:
    struct Frame { int64_t ts; std::vector<float> v; };
    std::vector<float> wraps_;
    std::deque<Frame> frames_;
    std::deque<std::pair<unsigned long, int64_t>> transits_;   // arrival, arrival - ts
    int64_t lastTs_ = 0;
    bool haveTs_ = false;
    unsigned long lastArrival_ = 0;
    float delay_ = 0, target_ = 0;
    unsigned long lastSample_ = 0;
    double clock_ = 0, period_ = 0;       // pushRegular(): rebuilt sender time of the last frame, period (ms)
    unsigned long lastRegular_ = 0;
    double play_ = 0;                     // playback time on the sender's clock (ms)
    bool playing_ = false;
};
