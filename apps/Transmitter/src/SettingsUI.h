// The settings window: connection (search, pair, unpair), the droid's input mappings (receiver-side mixes)
// and its parameters. Opened with View/Back; the gamepad navigates it, and the droid gets neutral values
// while it is open.
#pragma once

#include "Link.h"
#include "imgui.h"
#include <string>

//! Which 3D model the stage shows. The settings window edits it and sets `changed` (main then loads the model and
//! saves the choice) or `openDialog` (main shows the file dialog).
struct ModelChoice {
    std::string path;          // model file; empty = the built-in D-O, if compiled in
    bool zUp = false;          // the file's up axis is z (common for STL)
    int turns = 0;             // quarter turns about the vertical
    std::string modelsDir;     // OBJ and STL files here are listed for picking
    std::string status;        // what is loaded, or why loading failed
    bool changed = false, openDialog = false;
};

namespace SettingsUI {
    //! Draws the window while *open. `live` is the current gamepad input (for the mapping preview, not sent).
    //! Selects a tab ("connection", "mappings", "parameters") the next time the window is drawn.
    void selectTab(const std::string& name);
    void draw(bool* open, Link& link, const LinkStatus& st, const ControlInput& live, ImFont* font, float scale,
              ModelChoice& model);
}
