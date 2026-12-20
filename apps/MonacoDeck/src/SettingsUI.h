// The settings window: the droid setups (new droid, switch, copy, rename, delete; search, pair, unpair), the droid's
// input mappings (receiver-side mixes), its parameters and telemetry, and the display. Opened with View/Back; the droid keeps getting the live input (touch/mouse operate the
// window), or -- with "keep driving" off -- the gamepad navigates it and the droid gets neutral values
// while it is open.
#pragma once

#include "Link.h"
#include "Setups.h"
#include "imgui.h"
#include <string>
#include <utility>
#include <vector>

//! Settings saved between runs: the droid setups and which one is in use, display mode and which 3D model the stage
//! shows. The settings window edits them and sets `changed` (main then applies and saves them; `linkChanged`: restarts
//! the link with the current setup) or `openDialog` (main shows the file dialog).
struct AppPrefs {
    std::string setupsDir;     // where the setups are stored (Setups.h)
    std::vector<DroidSetup> setups;
    std::string current;       // id of the setup in use; empty: none (no link runs)
    DroidSetup draft;          // "New droid": the setup being made -- in use while searching and pairing, stored
    bool drafting = false;     // once it is named
    std::string draftPrevious; // the setup in use before the draft: back to it if the draft is dropped; saved instead
    std::vector<std::string> removeAfterStop;   // setups whose files main deletes once the link has stopped
    std::pair<std::string, std::string> copyPairing;   // Copy: main copies the pairing file (from, to ids) once the
                                                       // link has stopped and saved it
    //! The setup in use (the draft while one is made), nullptr if none
    DroidSetup* currentSetup() {
        if(drafting && current == draft.id) return &draft;
        for(auto& s: setups) if(s.id == current) return &s;
        return nullptr;
    }
    std::string defaultKey;    // the default password's key (hex; never the password); empty: none; saved
    int telemetryRate = 25;    // extended telemetry stream from the droid, frames per second (0 = off); saved
    bool driveInMenu = true;   // the droid keeps getting the live input while the settings window is open (the
                               // gamepad then doesn't navigate it: touch or mouse); saved
    std::string cameraStatus;  // the droid camera's state (set by main, for the Display tab)
    std::string modelInUse;    // what the stage shows (set by main, for the Telemetry tab)
    bool connected = true;     // the link runs (Connect / Disconnect in the settings); not saved, the app connects at start
    bool linkChanged = false;
    bool fullscreen = true;    // borderless full screen; F11 / Alt+Enter toggle
    int layout = 0;            // the main screen: 0 = by the input (a gamepad connected: its layout), 1 = gamepad
                               // (controls shown small, large action bar), 2 = mouse / touch; saved
    bool rightPrimary = false; // the right half is the primary remote (by default it drives), the left the
                               // secondary; for left-handers; saved
    // The model the stage shows: the choice of the setup in use (DroidSetup::model; main loads it when the setup
    // changes and stores the settings window's changes in the setup), the app's own (below) when none is in use
    std::string path;          // a URDF model (…/model.urdf) or a single OBJ/STL file; empty = the droid's model
    bool zUp = false;          // the file's up axis is z (common for STL)
    int turns = 0;             // quarter turns about the vertical
    std::string appPath;       // the choice without a setup; saved in the settings. Setups from before models per
    bool appZUp = false;       // droid start with it
    int appTurns = 0;
    std::string modelOwner = "\x01";   // the setup whose choice path/zUp/turns hold ("": the app's; main syncs)
    bool modelFromCommandLine = false;  // --model: a preview, not stored in the setup
    std::string modelsDir;     // OBJ and STL files here are listed for picking
    std::string status;        // what is loaded, or why loading failed
    // Labels on the main screen. They depend on the droid's mappings; empty: the control's own name.
    std::string stickTitle[2], stickY[2], stickX[2];   // [left, right]
    std::string buttonLabel[8];                         // D-pad down, right, left, up; A, B, X, Y
    // Skins (Skin.h): which one the screen uses is the setup's skin, else this default skin, else Deck's own
    std::string skin;          // your default skin's folder; empty: Deck's own (Default); saved
    std::string skinOverride;  // --skin: used for every setup, not saved
    std::string skinInUse, skinName;          // set by main: the skin in use, its folder and name
    std::vector<std::string> skinWarnings;    // and what couldn't be read in it
    bool reloadSkins = false;  // read the skins' files again ("Reload" in the settings)
    bool changed = false, openDialog = false;
};

namespace SettingsUI {
    //! Draws the window while *open. `live` is the current gamepad input (for the mapping preview, not sent).
    //! Selects a tab ("droids", "mappings", "parameters", "telemetry", "display") the next time the window is drawn.
    void selectTab(const std::string& name);
    void draw(bool* open, Link& link, const LinkStatus& st, const ControlInput& live, ImFont* font, float scale,
              AppPrefs& prefs);
}
