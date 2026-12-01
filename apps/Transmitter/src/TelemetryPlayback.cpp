#include "TelemetryPlayback.h"

#include <algorithm>
#include <cmath>

static const unsigned long TRANSIT_WINDOW_MS = 2000;   // transit statistics over the last 2 s
static const int64_t KEEP_MS = 1000;                    // frames kept (sender time)
static const unsigned long STALL_MS = 1000;             // a gap this long starts over
static const float MIN_DELAY = 10, MAX_DELAY = 300;     // ms

void TelemetryPlayback::setWraps(const std::vector<float>& wraps) {
    wraps_ = wraps;
    clear();
}

void TelemetryPlayback::clear() {
    frames_.clear();
    transits_.clear();
    haveTs_ = false;
    delay_ = target_ = 0;
}

void TelemetryPlayback::push(uint16_t timestamp, unsigned long arrivalMs, const std::vector<float>& values) {
    int64_t ts = timestamp;
    if(haveTs_) {   // unwrap: the shortest step from the last timestamp
        int16_t step = int16_t(uint16_t(timestamp - uint16_t(lastTs_ & 0xffff)));
        ts = lastTs_ + step;
    }
    pushFull(ts, arrivalMs, values);
}

void TelemetryPlayback::pushFull(int64_t ts, unsigned long arrivalMs, const std::vector<float>& values) {
    // start over after a stall, or when the sender's clock jumps back (restart)
    if(haveTs_ && (arrivalMs - lastArrival_ > STALL_MS || ts < lastTs_ - 500)) clear();
    if(haveTs_ && ts <= lastTs_) return;   // late or duplicate
    haveTs_ = true;
    lastTs_ = ts;
    lastArrival_ = arrivalMs;

    std::vector<float> v = values;
    if(!frames_.empty()) {   // unwrap against the previous frame, so interpolation takes the short way
        const std::vector<float>& p = frames_.back().v;
        for(size_t i = 0; i < v.size() && i < wraps_.size() && i < p.size(); i++) {
            float w = wraps_[i];
            if(w <= 0) continue;
            float d = v[i] - p[i];
            v[i] = p[i] + (d - w * std::round(d / w));
        }
    }
    frames_.push_back({ts, v});
    while(!frames_.empty() && frames_.front().ts < ts - KEEP_MS) frames_.pop_front();

    // transit = arrival - sender time (plus an unknown constant clock offset): its minimum is the fastest path,
    // the spread above it the jitter to cover
    transits_.push_back({arrivalMs, int64_t(arrivalMs) - ts});
    while(!transits_.empty() && arrivalMs - transits_.front().first > TRANSIT_WINDOW_MS) transits_.pop_front();
    std::vector<int64_t> d;
    for(auto& t: transits_) d.push_back(t.second);
    std::sort(d.begin(), d.end());
    int64_t minD = d.front();
    float jitter = float(d[std::min(d.size() - 1, size_t(d.size() * 0.95))] - minD);
    float period = 0;
    if(frames_.size() >= 2) period = float(frames_.back().ts - frames_.front().ts) / float(frames_.size() - 1);
    target_ = std::max(MIN_DELAY, std::min(MAX_DELAY, jitter + period + 5));
    if(delay_ == 0) delay_ = target_;
}

bool TelemetryPlayback::sample(unsigned long nowMs, std::vector<float>& out) {
    if(frames_.empty()) return false;
    // ease the delay toward its target (~0.5 s), so playback doesn't jump when the jitter estimate changes
    float dt = lastSample_ ? float(nowMs - lastSample_) : 0;
    lastSample_ = nowMs;
    delay_ += (target_ - delay_) * std::min(1.0f, dt / 500.0f);

    int64_t minD = transits_.empty() ? 0 : transits_.front().second;
    for(auto& t: transits_) minD = std::min(minD, t.second);
    double t = double(int64_t(nowMs) - minD) - delay_;   // playback time on the sender's clock

    const Frame* a = &frames_.front();
    const Frame* b = a;
    if(t >= frames_.back().ts) a = b = &frames_.back();   // no newer frame: hold the newest (no extrapolation)
    else if(t > frames_.front().ts) {
        for(size_t i = 1; i < frames_.size(); i++)
            if(frames_[i].ts >= t) { a = &frames_[i - 1]; b = &frames_[i]; break; }
    }
    float f = b->ts > a->ts ? float((t - a->ts) / double(b->ts - a->ts)) : 1.0f;
    out.resize(b->v.size());
    for(size_t i = 0; i < out.size(); i++) {
        float va = i < a->v.size() ? a->v[i] : b->v[i];
        out[i] = va + (b->v[i] - va) * f;
    }
    return true;
}
