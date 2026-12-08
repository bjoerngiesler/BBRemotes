// The UI font of Monaco Deck and the Simulator: a TrueType font that comes with the system, so the apps ship none.
// Without one, Dear ImGui's built-in font is used -- a 13-pixel bitmap font that looks blocky at the Deck's sizes.
#pragma once

#include "imgui.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

//! Where the systems keep a font that suits: macOS, Windows, then the usual Linux places (Fedora / Bazzite,
//! Arch / SteamOS, Debian / Ubuntu)
inline std::vector<std::string> systemFontCandidates() {
    std::vector<std::string> c = {
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
    };
#if defined(_WIN32)
    const char* win = getenv("WINDIR");
    std::string fonts = std::string(win ? win : "C:\\Windows") + "\\Fonts\\";
    c.push_back(fonts + "segoeui.ttf");   // Segoe UI, Windows' own UI font
    c.push_back(fonts + "arial.ttf");
#endif
    for(const char* p: {"/usr/share/fonts/google-noto/NotoSans-Regular.ttf", "/usr/share/fonts/google-noto-vf/NotoSans[wght].ttf",
                        "/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
                        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"})
        c.push_back(p);
    return c;
}

//! The first of those fonts that loads, at `size` pixels; ImGui's built-in font if none does
inline ImFont* loadSystemFont(ImGuiIO& io, float size = 16.0f) {
    for(const std::string& path: systemFontCandidates()) {
        if(FILE* f = fopen(path.c_str(), "rb")) {
            fclose(f);
            if(ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), size)) return font;
        }
    }
    return io.Fonts->AddFontDefault();
}
