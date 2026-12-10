// The Channels window: how busy each radio channel is, for finding a quiet one when a link is flaky. A diagnostic
// tool like the Monaco remotes' Channel... meter, for links whose radio can measure: a satellite transceiver on
// ESP-NOW or XBee (Link::requestSpectrum()). Opened from the settings (Droids, the setup in use: Channels...); a
// window of its own that stays open, and in front, beside the stage while driving.
//
// One bar per channel, the current one marked. Measure runs one measurement (the link pauses for about a second, so
// only on request). Clicking a bar selects that channel; "Switch to channel N" moves the link there, with the
// paired droid (Link::requestChannel()).
#pragma once

#include "Link.h"
#include "SettingsUI.h"
#include "imgui.h"

namespace ChannelsUI {
    void open();
    //! Call every frame, after the settings window (so it's drawn in front of it). Also when closed: a channel change
    //! that finished is written into the setup in use (the channel a Monaco remote as the bridge starts on).
    void draw(Link& link, const LinkStatus& st, ImFont* font, float scale, AppPrefs& prefs);
}
