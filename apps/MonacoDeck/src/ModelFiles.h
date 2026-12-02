// Where droid models (URDF folders, see apps/models) are found: the app's own model folder first (a builder's models,
// e.g. with real meshes), then the ones that come with the app.
#pragma once

#include <SDL3/SDL.h>
#include <string>
#include <sys/stat.h>
#include <vector>

//! The model.urdf of the model `name`, or "" if none is found. `userDir`: the app's model folder (may be empty).
inline std::string findDroidModel(const std::string& name, const std::string& userDir) {
    if(name.empty()) return "";
    std::vector<std::string> dirs;
    if(!userDir.empty()) dirs.push_back(userDir + "/");
    if(const char* base = SDL_GetBasePath()) {
        std::string b = base;
        dirs.push_back(b + "models/");        // packaged: next to the program
        dirs.push_back(b + "../models/");     // source tree: apps/<App>/ -> apps/models
    }
    struct stat st;
    for(auto& d: dirs) {
        std::string p = d + name + "/model.urdf";
        if(stat(p.c_str(), &st) == 0) return p;
    }
    return "";
}
