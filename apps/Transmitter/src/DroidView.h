// DroidView: draws the droid's 3D model (the same CAD model as the browser simulation) into an ImGui draw list.
// A small software renderer: per-part transform, back-face culling, depth sort (painter's algorithm), flat
// shading. Enough for one model of a few ten thousand triangles at 60 fps, with no GPU API beyond what ImGui
// already uses.
#pragma once

#include "imgui.h"
#include <cstdint>
#include <string>
#include <vector>

struct ModelPartInfo {
    const char* name;
    unsigned vOff, nV, iOff, nI;
    bool i32;
};

class DroidView {
public:
    //! What the model shows. Angles in degrees.
    struct Pose {
        float headPitch = 0;    // + = up
        float headHeading = 0;  // + = to the droid's right
        float headRoll = 0;     // + = top to the droid's left
        float wheelAngle = 0;   // radians, + = rolling forward
        float bodyTilt = 0;     // chassis about the axle, + = forward
        float yaw = 0;          // whole droid about the vertical, + = to the right
    };
    struct Camera {
        float azimuth = 40;     // degrees around the vertical; 0 = from the droid's right side, + = more from the front
        float elevation = 18;   // degrees above the horizon
        float distance = 1.05;  // meters from the target
    };

    //! Decodes the embedded D-O model. Returns false (and draws nothing) if it is missing or broken.
    bool loadDO();
    bool loaded() const { return !parts_.empty(); }

    //! Draws the droid centred on `center`, `pixelsPerUnit` = screen pixels per unit of focal length.
    void draw(ImDrawList* dl, ImVec2 center, float focalPixels, const Camera& cam, const Pose& pose);

private:
    struct Part {
        std::string name;
        std::vector<float> v;        // xyz
        std::vector<uint32_t> idx;   // triangles
        float r, g, b;
    };
    struct Tri { float depth; ImVec2 a, b, c; ImU32 col; };
    std::vector<Part> parts_;
    float headPivot_[3] = {0, 0, 0};
    std::vector<float> scratch_;     // transformed vertices: world xyz
    std::vector<Tri> tris_;
};
