// ModelAnimator: joint values of a URDF droid model from telemetry, through the model's bbr:source bindings (see
// UrdfModel.h and Documentation/Droid Models and Telemetry.md). Each joint takes the first of its sources that has
// data: an extended telemetry channel, a base telemetry field, an integral of one, or the odometry position.
#pragma once

#include "UrdfModel.h"
#include <map>
#include <string>

class ModelAnimator {
public:
    //! Base telemetry, as the state packet carries it (degrees and m/s)
    struct Base {
        bool valid = false;
        float speed = 0, pitch = 0, roll = 0, heading = 0;
    };

    void setModel(const UrdfModel* model) { model_ = model; reset(); }
    void reset() { joints_.clear(); integrals_.clear(); odomX_ = odomY_ = 0; }
    //! Advances by dt seconds. `channels`: extended telemetry, "group.name" -> value (empty if none).
    void update(float dt, const std::map<std::string, float>& channels, const Base& base);
    const std::map<std::string, float>& joints() const { return joints_; }
    //! Where the droid is over ground (from base_x/base_y), for drawing the ground under it
    float positionX() const;
    float positionY() const;
    //! Heading (base_yaw), radians, counter-clockwise
    float yaw() const;
    //! Which source drives each joint now ("telemetry", "state", "integrate", "odometry", "-") -- for display
    const std::map<std::string, std::string>& activeSources() const { return active_; }

private:
    const UrdfModel* model_ = nullptr;
    std::map<std::string, float> joints_, integrals_;
    std::map<std::string, std::string> active_;
    float odomX_ = 0, odomY_ = 0;
};
