// Where droid models (URDF folders, see apps/models) are found: the app's own model folder first (a builder's models,
// e.g. with real meshes), then the ones that come with the app.
#pragma once

#include <SDL3/SDL.h>
#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

//! Where models are looked for, in order: the app's model folder, then the ones that come with the app.
inline std::vector<std::string> droidModelDirs(const std::string& userDir) {
    std::vector<std::string> dirs;
    if(!userDir.empty()) dirs.push_back(userDir + "/");
    if(const char* base = SDL_GetBasePath()) {
        std::string b = base;
        dirs.push_back(b + "models/");        // packaged: next to the program
        dirs.push_back(b + "../models/");     // source tree: apps/<App>/ -> apps/models
    }
    return dirs;
}

//! All models found (name, model.urdf path), by name; a model in the app's folder hides one of the same name
//! that comes with the app.
inline std::vector<std::pair<std::string, std::string>> listDroidModels(const std::string& userDir) {
    std::vector<std::pair<std::string, std::string>> out;
    std::set<std::string> seen;
    for(const std::string& d: droidModelDirs(userDir)) {
        std::error_code ec;
        std::vector<std::string> names;
        for(auto& e: std::filesystem::directory_iterator(d, ec))
            if(e.is_directory(ec) && std::filesystem::exists(e.path() / "model.urdf", ec)) names.push_back(e.path().filename().string());
        std::sort(names.begin(), names.end());
        for(auto& n: names) if(seen.insert(n).second) out.push_back({n, d + n + "/model.urdf"});
    }
    return out;
}

//! The builder's colours for a model: <name>-colors.txt in the app's model folder (recolours a model that comes with
//! the app without copying it). `urdfPath`: the model's model.urdf.
inline std::string droidModelColors(const std::string& urdfPath, const std::string& userDir) {
    std::filesystem::path p(urdfPath);
    return userDir.empty() ? "" : userDir + "/" + p.parent_path().filename().string() + "-colors.txt";
}

//! The model.urdf of the model `name`, or "" if none is found. `userDir`: the app's model folder (may be empty).
inline std::string findDroidModel(const std::string& name, const std::string& userDir) {
    if(name.empty()) return "";
    struct stat st;
    for(auto& d: droidModelDirs(userDir)) {
        std::string p = d + name + "/model.urdf";
        if(stat(p.c_str(), &st) == 0) return p;
    }
    return "";
}
