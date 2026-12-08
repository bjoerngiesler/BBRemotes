// The apps' icon: the Bavarian Builders logo, shared by Monaco Deck and the Simulator (which compiles this file
// from here). On macOS the app bundles carry it as well (Makefile, ../tools/make_app_bundle.sh).
#pragma once

#include <SDL3/SDL.h>

namespace appicon {
//! The logo as PNG (assets/bavarian_builders_logo.png, embedded by the Makefile)
extern const unsigned char logo_bb[];
extern const unsigned logo_bb_len;
//! Sets the logo as the window's icon: title bar and task bar on Linux, the Dock while running on macOS
void setWindowIcon(SDL_Window* window);
}
