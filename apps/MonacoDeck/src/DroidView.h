// DroidView: draws a droid's 3D model into an ImGui draw list. Models come from URDF folders (articulated, see
// apps/models), or from single OBJ or STL files (unarticulated: the whole model turns with the steering).
// A small software renderer: per-part transform, back-face culling, depth sort (painter's algorithm), flat
// shading. Enough for one model of a few ten thousand triangles at 60 fps, with no GPU API beyond what ImGui
// already uses.
#pragma once

#include "imgui.h"
#include "UrdfModel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

class DroidView {
public:
    //! What the model shows. Angles in degrees.
    struct Pose {
        float headPitch = 0;    // + = up
        float headHeading = 0;  // + = to the droid's right
        float headRoll = 0;     // + = top to the droid's left
        float wheelAngle = 0;   // radians, + = rolling forward (both wheels, or the left one if wheelAngleR is set)
        float wheelAngleR = NAN;// radians: the right wheel separately (NAN: as wheelAngle)
        float bodyTilt = 0;     // chassis about the axle, + = forward
        float neckTilt = 0;     // neck (and head) about the axle, + = forward
        float yaw = 0;          // whole droid about the vertical, + = to the right
    };
    //! A triangle of the scene around the droid (obstacles), drawn sorted together with the droid's.
    //! World frame as for drawGround(): x forward, y up, z to the right, metres.
    struct SceneTri { float v[9]; float r, g, b; };
    struct Camera {
        float azimuth = 40;     // degrees around the vertical; 0 = from the droid's right side, + = more from the front
        float elevation = 18;   // degrees above the horizon
        float distance = 1.05;  // meters from the target
        // Orthographic (an elevation: side or front view): no perspective, focalPixels is pixels per metre.
        bool ortho = false;
        // Cutaway (URDF): links marked shell lose their half towards the viewer, links marked inside appear
        bool cutaway = false;
        float targetY = 0.11f;  // height of the point the camera looks at (model frame), metres
    };

    //! A simple D-O made of primitives (wheel halves, chassis, neck, dome head), articulated like the CAD model:
    //! the last resort when no URDF model is found. Always succeeds.
    void loadSimpleDO();
    //! Loads an OBJ (with .mtl colours, if present) or STL (binary or text) file. The model is scaled to droid size
    //! and centred; `zUp` for models whose up axis is z, `quarterTurns` turns it about the vertical in 90 degree
    //! steps (the front should face +x). Returns false with a message in `error`; the previous model stays.
    bool loadFile(const std::string& path, bool zUp, int quarterTurns, std::string& error);
    bool loaded() const { return !parts_.empty(); }

    //! Loads a URDF model (see UrdfModel.h) with its meshes. Returns false with a message; the previous model stays.
    //! Colours by material name come from colors.txt in the model's folder, then from `colorsFile` (if given), then
    //! from `colors` (the same format as text, e.g. the droid variant's: a Sphero R2-Q5 on the R2 model).
    bool loadURDF(const std::string& path, std::string& error, const std::string& colorsFile = "", const std::string& colors = "");
    bool isURDF() const { return urdfMode_; }
    //! The URDF model's height above its ground (z = 0) with all joints at zero, metres
    float urdfHeight() const { return urdfHeight_; }
    //! Its size for framing in a view: the height, or for a long, low droid (a mouse droid) its larger extent over
    //! the ground, whichever is more (D-O, BB-8 and R2-D2 are taller than long)
    float urdfFrameSize() const { return std::max(urdfHeight_, urdfFootprint_); }
    //! Scene triangles for the following draw calls (nullptr: none), at `offset` (subtracted: where the droid is,
    //! as x, y, z of the world frame -- the view keeps the droid in the middle).
    void setScene(const std::vector<SceneTri>* tris, float ox, float oy, float oz) { scene_ = tris; sceneOff_[0] = ox; sceneOff_[1] = oy; sceneOff_[2] = oz; }
    const UrdfModel& urdf() const { return urdf_; }
    //! Draws a URDF model with these joint values (by joint name; missing ones are 0). The model's z = 0 (the
    //! ground) lands at height `groundY` of the view (e.g. minus the wheel radius, as for drawGround()).
    void drawURDF(ImDrawList* dl, ImVec2 center, float focalPixels, const Camera& cam, const std::map<std::string, float>& joints,
                  float groundY);
    //! Triangle count of the current model
    size_t triangles() const;

    //! Draws the droid centred on `center`, `pixelsPerUnit` = screen pixels per unit of focal length.
    void draw(ImDrawList* dl, ImVec2 center, float focalPixels, const Camera& cam, const Pose& pose);
    //! Draws the ground under the droid (call before draw()), as seen from `cam`: a grid with lines every 0.5 m at
    //! height `groundY` in the model frame (minus the wheel radius). The droid stands at (worldX, worldZ) on the
    //! ground (x forward at the start, z to the right, meters). `trail`: points (x, z) it passed, drawn as a line.
    static void drawGround(ImDrawList* dl, ImVec2 center, float focalPixels, const Camera& cam, float groundY,
                           float worldX, float worldZ, const std::vector<std::pair<float, float>>* trail = nullptr);
    //! Draws only a trail on the ground, without the ground (same frame and arguments as drawGround()): the newest
    //! point in `color`, older ones fading out, and all of it fading out over `fadeWidth` pixels towards the edges
    //! of the screen rectangle `fadeMin`..`fadeMax`, so the trail ends softly at the edge of a view.
    //! Draws a disc on the ground under the droid (same frame as drawGround()): `radius` metres in `color`, then
    //! fading to transparent over `feather` metres -- a shadow that lies on the floor from every camera angle.
    static void drawGroundDisc(ImDrawList* dl, ImVec2 center, float focalPixels, const Camera& cam, float groundY,
                               float radius, float feather, ImU32 color);
    static void drawTrail(ImDrawList* dl, ImVec2 center, float focalPixels, const Camera& cam, float groundY,
                          float worldX, float worldZ, const std::vector<std::pair<float, float>>& trail, ImU32 color,
                          float thickness, ImVec2 fadeMin, ImVec2 fadeMax, float fadeWidth);

private:
    struct Part {
        std::string name;
        std::vector<float> v;        // xyz
        std::vector<uint32_t> idx;   // triangles
        float r, g, b;
        std::vector<float> n;        // per vertex: normal, averaged over the faces around it (see smoothNormals())
        int link = -1;               // URDF: the link it belongs to, and the visual's origin in it (R row-major, t)
        int cutaway = 0;             // UrdfLink::Cutaway
        float vis[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    };
    void render(ImDrawList* dl, ImVec2 center, float focal, const Camera& cam, const Pose* pose);
    //! Merges vertices at the same position (STL stores every triangle separately) and computes per-vertex
    //! normals, so the renderer can shade smoothly; called by every loader.
    static void smoothNormals(Part& p);
    struct Tri { float depth; ImVec2 a, b, c; ImU32 ca, cb, cc; };   // a colour per corner: smooth shading
    std::vector<Part> parts_;
    bool articulated_ = false;       // parts named head/wheelL/... move with the pose (the simple D-O only)
    float headPivot_[3] = {0, 0, 0};
    std::vector<float> scratch_;     // transformed vertices: world xyz
    std::vector<float> scratchN_;    // their normals, rotated with the part (smooth shading)
    std::vector<Tri> tris_;
    std::vector<uint64_t> order_, orderTmp_;   // depth sort: (key << 32 | triangle index), radix sorted
    const std::vector<SceneTri>* scene_ = nullptr;
    float sceneOff_[3] = {0, 0, 0};
    bool urdfMode_ = false;
    float urdfHeight_ = 0, urdfFootprint_ = 0;
    UrdfModel urdf_;
    std::vector<float> linkXf_;      // per link: R (9, row-major), t (3) in the view frame, set by drawURDF()
};
