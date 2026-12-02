// About: the info popup (logos, copyright, version) and the build's version string.
#pragma once

#include <SDL3/SDL.h>
#include "imgui.h"

namespace about {
//! The build: git describe (e.g. v0.3-12-g1a2b3c4, or a commit hash; "-dirty" with uncommitted changes) and date
const char* version();
//! Draws the popup while `open`; closes it with its button or a tap outside. `scale`: the drive screen's scale.
void draw(bool* open, SDL_Renderer* renderer, ImFont* font, float scale);
}
