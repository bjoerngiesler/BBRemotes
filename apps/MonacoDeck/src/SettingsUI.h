// The settings window: connection (search, pair, unpair), the droid's input mappings (receiver-side mixes)
// and its parameters. Opened with View/Back; the droid keeps getting the live input (touch/mouse operate the
// window), or -- with "keep driving" off -- the gamepad navigates it and the droid gets neutral values
// while it is open.
#pragma once

#include "Link.h"
#include "imgui.h"
#include <string>

//! Settings saved between runs: how to reach droids, display mode and which 3D model the stage shows. The settings
//! window edits them and sets `changed` (main then applies and saves them; `linkChanged`: restarts the link with
//! the new transport) or `openDialog` (main shows the file dialog).
struct AppPrefs {
    enum Transport { NETWORK, SATBRIDGE, BLUETOOTH, DROIDDEPOT, SPHERO };
    int transport = NETWORK;   // NETWORK: UDP; SATBRIDGE: through a SatBridge on satDevice; BLUETOOTH: Monaco over BLE;
                               // DROIDDEPOT, SPHERO: those droids over BLE
    std::string satDevice;
    std::string satRadio;      // empty: a SatBridge board (radio as flashed); else a Monaco remote as the bridge, with
    int satChannel = 0;        // this radio ("espnow", "xbee", "ble", "udp") and channel (0: its default)
    int telemetryRate = 25;    // extended telemetry stream from the droid, frames per second (0 = off); saved
    bool driveInMenu = true;   // the droid keeps getting the live input while the settings window is open (the
                               // gamepad then doesn't navigate it: touch or mouse); saved
    std::string modelInUse;    // what the stage shows (set by main, for the Telemetry tab)
    bool connected = true;     // the link runs (Connect / Disconnect in the settings); not saved, the app connects at start
    bool linkChanged = false;
    bool fullscreen = true;    // borderless full screen; F11 / Alt+Enter toggle
    std::string path;          // a URDF model (…/model.urdf) or a single OBJ/STL file; empty = the droid's model
    bool zUp = false;          // the file's up axis is z (common for STL)
    int turns = 0;             // quarter turns about the vertical
    std::string modelsDir;     // OBJ and STL files here are listed for picking
    std::string status;        // what is loaded, or why loading failed
    // Labels on the main screen. They depend on the droid's mappings; empty: the control's own name.
    std::string stickTitle[2], stickY[2], stickX[2];   // [left, right]
    std::string buttonLabel[8];                         // D-pad down, right, left, up; A, B, X, Y
    bool changed = false, openDialog = false;
};

namespace SettingsUI {
    //! Draws the window while *open. `live` is the current gamepad input (for the mapping preview, not sent).
    //! Selects a tab ("connection", "mappings", "parameters") the next time the window is drawn.
    void selectTab(const std::string& name);
    void draw(bool* open, Link& link, const LinkStatus& st, const ControlInput& live, ImFont* font, float scale,
              AppPrefs& prefs);
}
