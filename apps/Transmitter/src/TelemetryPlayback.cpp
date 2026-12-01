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
    lastRegular_ = 0;
    playing_ = false;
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
    float jitter = float(d[std::min(d.size() - 1, size_t(d.size() * 0.99))] - minD);
    float period = 0;
    if(frames_.size() >= 2) period = float(frames_.back().ts - frames_.front().ts) / float(frames_.size() - 1);
    // the next frame must be there before playback reaches it: one period plus the worst jitter, and a margin
    target_ = std::max(MIN_DELAY, std::min(MAX_DELAY, period + jitter * 1.25f + 10));
}

void TelemetryPlayback::pushRegular(unsigned long arrivalMs, const std::vector<float>& values) {
    double a = double(arrivalMs);
    if(period_ <= 0 || lastRegular_ == 0 || arrivalMs - lastRegular_ > STALL_MS) {
        // (re)start: the first interval seeds the period; until then, 100 ms
        period_ = lastRegular_ && arrivalMs - lastRegular_ <= STALL_MS ? std::max(5.0, a - double(lastRegular_)) : 100.0;
        clock_ = a;
    } else {
        // the next tick(s) of the sender's clock: as many periods as fit (lost frames), at least one
        double n = std::max(1.0, std::round((a - clock_) / period_));
        double predicted = clock_ + n * period_;
        double err = a - predicted;              // + late, - early
        // the clock runs at the lower envelope of the arrivals: follow early frames quickly, late ones slowly
        clock_ = predicted + err * (err < 0 ? 0.3 : 0.02);
        period_ += err / n * 0.01;               // and the rate slowly
        period_ = std::max(5.0, std::min(1000.0, period_));
    }
    lastRegular_ = arrivalMs;
    pushFull(int64_t(std::llround(clock_)), arrivalMs, values);
}

bool TelemetryPlayback::sample(unsigned long nowMs, std::vector<float>& out) {
    if(frames_.empty()) return false;
    // Where playback should be on the sender's clock: behind the least-delayed frame by the delay. The playback
    // clock follows that by running up to 3 % fast or slow, never jumping (the minimum transit and the delay
    // change in steps as frames enter and leave the window); only far off (start, after a stall) it snaps.
    int64_t minD = transits_.front().second;
    for(auto& t: transits_) minD = std::min(minD, t.second);
    double want = double(int64_t(nowMs) - minD) - target_;
    double dt = lastSample_ ? double(nowMs - lastSample_) : 0;
    lastSample_ = nowMs;
    if(!playing_ || std::fabs(want - play_) > 250) { play_ = want; playing_ = true; }
    else {
        play_ += dt;
        double slew = 0.03 * dt;
        play_ += std::max(-slew, std::min(slew, want - play_));
    }
    delay_ = float(double(int64_t(nowMs) - minD) - play_);
    double t = play_;

    const Frame* a = &frames_.front();
    const Frame* b = a;
    if(t >= frames_.back().ts) {
        // no newer frame yet (lost, or late): carry on along the last two frames for up to one of their
        // intervals, then hold -- so a lost frame doesn't stop the model and snap it on when the next one comes
        b = &frames_.back();
        a = frames_.size() >= 2 ? &frames_[frames_.size() - 2] : b;
        if(b->ts > a->ts) t = std::min(t, double(b->ts + (b->ts - a->ts)));
        else a = b;
    } else if(t > frames_.front().ts) {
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
