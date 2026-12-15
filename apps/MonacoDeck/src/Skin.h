// Skins: how Monaco Deck looks, read while it runs from a folder with a skin.txt -- colours by role, four colours for
// the settings windows, a font and a background image. How to make one: doc/skins.md.
#pragma once

#include "imgui.h"
#include <SDL3/SDL.h>
#include <map>
#include <string>
#include <vector>

// The colours in use, by role. Every drawing call names one of these; skin::apply() sets them. The values here
// are Deck's own skin, Default.
namespace ui {
    // main screen: surfaces
    inline ImU32 BG        = IM_COL32(14, 18, 24, 255);     // background
    inline ImU32 PANEL     = IM_COL32(20, 26, 34, 255);     // panel: the stick cards, chips
    inline ImU32 PANEL2    = IM_COL32(15, 20, 27, 255);     // panel2: boxes inside cards, the windows' title bar
    inline ImU32 RAISED    = IM_COL32(34, 42, 54, 255);     // raised: buttons, the droid icon's disc
    inline ImU32 RAISED_HI = IM_COL32(48, 58, 74, 255);     // raisedHover
    inline ImU32 WELL      = IM_COL32(11, 15, 20, 255);     // well: input fields
    inline ImU32 BORDER    = IM_COL32(29, 36, 48, 255);     // border
    inline ImU32 TRACK     = IM_COL32(38, 48, 64, 255);     // track: slider tracks, the droid box's frame
    inline ImU32 PILL      = IM_COL32(22, 28, 37, 255);     // pill: the droid box, action buttons
    inline ImU32 FLOOR     = IM_COL32(24, 31, 42, 255);     // stageFloor: the disc under the droid
    inline ImU32 TRAIL     = IM_COL32(255, 138, 61, 190);   // stageTrail: where the droid went
    // text
    inline ImU32 TEXT      = IM_COL32(233, 237, 243, 255);  // text
    inline ImU32 MUTED     = IM_COL32(147, 160, 180, 255);  // muted
    inline ImU32 FAINT     = IM_COL32(110, 122, 140, 255);  // faint
    inline ImU32 LABEL     = IM_COL32(201, 210, 222, 255);  // label: on buttons and chips
    // accent
    inline ImU32 ACCENT    = IM_COL32(255, 138, 61, 255);   // accent: the primary half, lit frames
    inline ImU32 LIT       = IM_COL32(42, 29, 18, 255);     // accentLit: a lit button's face
    inline ImU32 SEL       = IM_COL32(74, 50, 32, 255);     // accentSelected: the selected tab
    inline ImU32 BTN_HOVER = IM_COL32(60, 46, 34, 255);     // buttonHover
    inline ImU32 BLUE      = IM_COL32(111, 182, 255, 255);  // info: the secondary half
    // the droid icon in the droid box
    inline ImU32 SHELL     = IM_COL32(215, 219, 225, 255);  // shell
    // status
    inline ImU32 OK        = IM_COL32(79, 209, 161, 255);   // statusOk: battery OK, link live
    inline ImU32 LOW       = IM_COL32(255, 138, 61, 255);   // statusLow: battery low, warnings in the settings
    inline ImU32 WARN      = IM_COL32(226, 104, 90, 255);   // statusCritical: battery critical, link error, errors
    inline ImU32 CHARGING  = IM_COL32(111, 182, 255, 255);  // statusCharging
    inline ImU32 NOTICE    = IM_COL32(226, 104, 90, 255);   // statusNotice: "No input", "Menu open"
    // the face buttons' badges: D-pad / A, B, X, Y
    inline ImU32 BADGE_BG[4] = {IM_COL32(31, 58, 46, 255), IM_COL32(71, 38, 26, 255), IM_COL32(27, 44, 71, 255), IM_COL32(58, 52, 24, 255)};
    inline ImU32 BADGE_FG[4] = {IM_COL32(111, 224, 168, 255), IM_COL32(255, 154, 138, 255), IM_COL32(140, 188, 255, 255), IM_COL32(242, 211, 107, 255)};
    // the settings, Channels and About windows (from the skin's four window colours, or the main screen's)
    inline ImU32 WIN_BG = IM_COL32(20, 26, 34, 255), WIN_FG = IM_COL32(233, 237, 243, 255);
    inline ImU32 WIN_CONTOUR = IM_COL32(29, 36, 48, 255), WIN_HL = IM_COL32(255, 138, 61, 255);
    inline ImU32 WIN_DIM = IM_COL32(147, 160, 180, 255);    // dimmed text: hints, labels
    inline ImU32 WIN_RAISED = IM_COL32(34, 42, 54, 255), WIN_WELL = IM_COL32(11, 15, 20, 255);

    inline ImVec4 vec(ImU32 c) { return ImColor(c); }
    //! a mixed t of the way towards b (alpha from a)
    ImU32 mix(ImU32 a, ImU32 b, float t);
    //! c with its alpha multiplied by a/255
    inline ImU32 alpha(ImU32 c, int a) { return (c & ~IM_COL32_A_MASK) | (ImU32(((c >> IM_COL32_A_SHIFT) & 0xff) * a / 255) << IM_COL32_A_SHIFT); }
    //! true for a light colour (relative luminance over 0.5)
    bool light(ImU32 c);
}

namespace skin {
    //! A skin as read: its own settings over its base's, over Default's
    struct Skin {
        std::string folder;      // its folder's name, as settings name it; "default": Deck's own, built in
        std::string dir;         // its folder, ending in "/" ("" for Default)
        std::string name, author;
        std::map<std::string, ImU32> colors;   // every role by its key (skin.txt), Default's where none is set
        bool windowColors = false;   // sets one of the four window.* colours: the windows are derived from them
        std::string image;       // background image file ("": none)
        float imageDim = 0;      // 0..0.9: black over the image
        int imageFit = 0;        // 0 cover, 1 contain, 2 stretch
        std::string font;        // font file ("": the system font)
        float fontScale = 1;     // 0.85..1.25
        std::vector<std::string> warnings;   // what couldn't be read (unknown keys, bad values, missing files)
        std::map<std::string, long long> files;   // the files it was read from, with their times (for reloading)
    };
    //! A skin found, for lists
    struct Entry {
        std::string folder, name, dir;
        bool bundled = false;    // comes with the app
        ImU32 swatch[4] = {};    // background, panel, text, accent
    };

    //! Your own skins' folder (<settings>/skins); searched before the ones that come with the app
    void setUserDir(const std::string& dir);
    const std::string& userDir();
    //! The skins found (Default not included), by name; one in your folder hides one of the same folder name that
    //! comes with the app
    std::vector<Entry> list();
    //! A skin folder of that name is found ("default" always is)
    bool exists(const std::string& folder);
    //! The skin to use: the droid setup's if it names one that exists, else your default skin if set and found,
    //! else Default
    std::string choose(const std::string& setupSkin, const std::string& defaultSkin);
    //! Reads a skin with its bases (not cached)
    Skin load(const std::string& folder);
    //! The skin, read once and then kept (switching droids reads nothing)
    const Skin& get(const std::string& folder);
    //! One of its files was changed, added or removed since it was read
    bool changedOnDisk(const Skin& s);
    //! Drops the kept skins, their images and fonts stay loaded until a skin needs them again
    void forgetAll();
    //! Makes it the skin in use: the ui:: colours and the ImGui style's colours and font scale
    void apply(const Skin& s, ImGuiStyle& style);
    //! The skin's font, loaded once; `fallback` (the system font) if it has none or it can't be loaded
    ImFont* font(const Skin& s, ImGuiIO& io, ImFont* fallback);
    //! Draws the skin's background image over the whole window (with its darkening); false if it has none
    bool drawBackground(const Skin& s, SDL_Renderer* renderer, ImDrawList* dl, ImVec2 displaySize);
}
