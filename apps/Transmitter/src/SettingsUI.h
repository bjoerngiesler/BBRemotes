// The settings window: connection (search, pair, unpair), the droid's input mappings (receiver-side mixes)
// and its parameters. Opened with View/Back; the gamepad navigates it, and the droid gets neutral values
// while it is open.
#pragma once

#include "Link.h"
#include "imgui.h"
#include <string>

namespace SettingsUI {
    //! Draws the window while *open. `live` is the current gamepad input (for the mapping preview, not sent).
    //! Selects a tab ("connection", "mappings", "parameters") the next time the window is drawn.
    void selectTab(const std::string& name);
    void draw(bool* open, Link& link, const LinkStatus& st, const ControlInput& live, ImFont* font, float scale);
}
