// UrdfModel: the subset of URDF a droid model needs (see Documentation/Droid Models and Telemetry.md): links with
// visuals (STL/OBJ meshes, box, cylinder, sphere; colour), joints (fixed, revolute, continuous, prismatic) with
// origin, axis and limits, and the bbr:source elements that say where a joint's value comes from.
// Coordinates as in URDF: x forward, y left, z up, metres, radians.
#pragma once

#include <map>
#include <string>
#include <vector>

struct UrdfSource {
    enum Kind { TELEMETRY, STATE, INTEGRATE, ODOMETRY };
    Kind kind = TELEMETRY;
    std::string key;            // channel "group.name"; state field; integrated source; odometry axis "x"/"y"
    float scale = 1, offset = 0;
};

struct UrdfVisual {
    enum Geometry { MESH, BOX, CYLINDER, SPHERE };
    Geometry geometry = BOX;
    std::string mesh;           // path, resolved against the model's folder
    float meshScale[3] = {1, 1, 1};
    float size[3] = {0.1f, 0.1f, 0.1f};   // box
    float radius = 0.05f, length = 0.1f;  // cylinder (along z), sphere
    float xyz[3] = {0, 0, 0}, rpy[3] = {0, 0, 0};
    float rgba[4] = {0.72f, 0.74f, 0.78f, 1};
    std::string material;       // the material's name: colours.txt in the model folder can recolour it by name
};

struct UrdfLink {
    std::string name;
    std::vector<UrdfVisual> visuals;
    // <bbr:cutaway role="shell|inside"/>: how the link appears in cutaway views (side and front elevations).
    // SHELL: its half towards the viewer is cut away (BB-8's ball); INSIDE: drawn only in cutaway views (the
    // mechanism inside the shell, which the normal view would show through the depth sort's seams).
    enum Cutaway { NORMAL, SHELL, INSIDE };
    Cutaway cutaway = NORMAL;
};

struct UrdfJoint {
    enum Type { FIXED, REVOLUTE, CONTINUOUS, PRISMATIC };
    std::string name, parent, child;
    Type type = FIXED;
    float xyz[3] = {0, 0, 0}, rpy[3] = {0, 0, 0};
    float axis[3] = {1, 0, 0};
    bool hasLimit = false;
    float lower = 0, upper = 0;
    std::vector<UrdfSource> sources;
    std::string mimic;          // <mimic joint=... multiplier=... offset=...>: value = mimic's value * mult + offset
    float mimicMultiplier = 1, mimicOffset = 0;
};

struct UrdfModel {
    std::string name, folder;
    std::vector<UrdfLink> links;
    std::vector<UrdfJoint> joints;

    //! Parses the file. Returns false with a message in `error`.
    bool load(const std::string& path, std::string& error);
    int linkIndex(const std::string& name) const;
};
