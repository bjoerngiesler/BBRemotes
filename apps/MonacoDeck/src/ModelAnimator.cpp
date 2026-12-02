#include "ModelAnimator.h"
#include <cmath>

static bool baseField(const ModelAnimator::Base& b, const std::string& key, float& v) {
    if(!b.valid) return false;
    if(key == "speed") v = b.speed;
    else if(key == "pitch") v = b.pitch;
    else if(key == "roll") v = b.roll;
    else if(key == "heading") v = b.heading;
    else return false;
    return true;
}

void ModelAnimator::update(float dt, const std::map<std::string, float>& channels, const Base& base) {
    if(model_ == nullptr) return;
    // odometry from speed over ground along the current heading (base_yaw as last computed)
    float yawNow = yaw(), speed = 0;
    if(baseField(base, "speed", speed)) {
        odomX_ += speed * cosf(yawNow) * dt;
        odomY_ += speed * sinf(yawNow) * dt;
    }
    for(const UrdfJoint& j: model_->joints) {
        if(j.type == UrdfJoint::FIXED) continue;
        std::string used = "-";
        for(const UrdfSource& s: j.sources) {
            float v = 0;
            bool have = false;
            switch(s.kind) {
            case UrdfSource::TELEMETRY: {
                auto it = channels.find(s.key);
                if(it != channels.end()) { v = it->second; have = true; }
                break;
            }
            case UrdfSource::STATE:
                have = baseField(base, s.key, v);
                break;
            case UrdfSource::INTEGRATE: {
                float rate = 0;
                std::string key = s.key.compare(0, 6, "state.") == 0 ? s.key.substr(6) : s.key;
                if(baseField(base, key, rate)) {
                    float& acc = integrals_[j.name];
                    acc += rate * s.scale * dt;
                    acc = fmodf(acc, 2 * float(M_PI) * 1000);   // keep it bounded (wheel angles)
                    joints_[j.name] = acc + s.offset;
                    used = "integrate";
                    goto next_joint;
                }
                break;
            }
            case UrdfSource::ODOMETRY:
                if(base.valid) { v = s.key == "y" ? odomY_ : odomX_; have = true; }
                break;
            }
            if(have) {
                joints_[j.name] = v * s.scale + s.offset;
                used = s.kind == UrdfSource::TELEMETRY ? "telemetry" : s.kind == UrdfSource::STATE ? "state" : "odometry";
                break;
            }
        }
    next_joint:
        // keep revolute joints within their limits (a model shouldn't fold through itself)
        if(j.type == UrdfJoint::REVOLUTE && j.hasLimit) {
            auto it = joints_.find(j.name);
            if(it != joints_.end()) it->second = std::fmax(j.lower, std::fmin(j.upper, it->second));
        }
        active_[j.name] = used;
    }
}

static float jointOr0(const std::map<std::string, float>& m, const char* n) {
    auto it = m.find(n);
    return it == m.end() ? 0.0f : it->second;
}
float ModelAnimator::positionX() const { return jointOr0(joints_, "base_x"); }
float ModelAnimator::positionY() const { return jointOr0(joints_, "base_y"); }
float ModelAnimator::yaw() const { return jointOr0(joints_, "base_yaw"); }
