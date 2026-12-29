# Monaco Deck

Drive Monaco droids from a PC or a handheld (ROG Ally, Steam Deck) with a gamepad. One executable: the gamepad is read with SDL3, the UI is Dear ImGui (vendored in [`third_party/imgui`](third_party/imgui/), MIT), JPEG decoding for the droid's camera is stb_image ([`third_party/stb`](third_party/stb/), public domain or MIT), and BBRemotes runs in its own thread that sends at 25 Hz, independent of the UI.

**Status:** first version. Sticks and buttons, settings for connection, mappings and parameters.

**Battery:** the droid's battery shows next to its name at the top: the voltage, green, orange when the droid says it's low, red when critical. Monaco droids report it in their base telemetry (nothing shows for a droid without a battery sensor); Sphero droids are asked when they connect and every 30 seconds (BB-8 also tells changes by itself, and its own limits and charge count go into the message and the log). Droid Depot droids don't report their battery.

**Droid view:** the center shows a 3D model of the droid, loaded from an OBJ (with its .mtl colours) or STL file. Pick it in the settings, tab "Display": from the models folder (listed there, gamepad-friendly) or with "Choose a file...". The choice is saved. Models are scaled to droid size and centred; "Z up" and "Turn 90 degrees" fix the orientation (the front should face the viewer's right at the start). Models from files are unarticulated for now -- they turn as a whole with the steering. Articulated models need the simulation's joint data (head pivot etc.), which will come with the simulation engine. Drag to orbit the camera, double-click to reset. A small software renderer ([`src/DroidView.cpp`](src/DroidView.cpp)) draws it through ImGui -- no extra GPU API; up to 400,000 triangles.

**Skins:** how the Deck looks -- the main screen's colours, four colours for the settings windows, a background image and the font -- comes from a skin, a folder with a `skin.txt` read while the app runs. Each droid setup can have its own (Settings, Display, "Skin for <droid>"); droids without one, and the screen without a droid, use your default skin, else Deck's own. Rebel (light) and Imperial (black and silver) come with the app; your own go in `<settings>/skins` ("Open the skins folder"), and the Deck shows each change to them as you save it. How to make one: [doc/skins.md](doc/skins.md).

**Plugins:** shared libraries Deck loads at startup, from `<settings>/plugins` and the app's own plugins folder. So far they add protocols and transports (a new radio, say); Settings > Display, Plugins lists what was loaded or refused, and why. A plugin must be built against the BBRemotes library of the Deck it runs in: Deck checks that and refuses it otherwise. Deck's BBRemotes is a shared library for that reason (`libbbremotes.dylib` in the app, `libbbremotes.so` / `bbremotes.dll` next to the program). Packages come with an example plugin in `examples/DeckPlugin` ([source](../../examples/DeckPlugin)), which adds the transport "Example: Monaco over UDP"; copy it into your plugins folder to try it. How to write one: [doc/plugins.md](doc/plugins.md).

**Droid camera:** a camera on the droid can be shown on the main screen. It doesn't go through Monaco: the Deck reads the camera itself, for now a network camera over HTTP -- an MJPEG stream (ESP32-CAM, IP webcam apps on a phone, mjpg-streamer, most network cameras) or a JPEG snapshot URL, fetched again and again (up to 20 a second). Turn it on in the settings, tab "Display", "Camera on <droid>": "Show the droid's camera" and its URL, e.g. `http://192.168.4.1:81/stream`, then "Connect" (or Enter); with a password `http://user:password@host/...`. Both are kept with the droid's setup. The camera then shows small at the top right of the stage; tap or click it and it fills the stage, with the 3D model small in its top right corner (at most a tenth of the picture), and the link state and telemetry top left -- tap the 3D model to swap back. Without pictures the small view says why ("Can't reach the camera at ...", "HTTP 401", ...). https isn't supported. A USB frame grabber (an FPV camera's video) may come later as another source.

The models folder is `~/Library/Application Support/Bavarian Builders/MonacoDeck/models` on macOS, `~/.local/share/Bavarian Builders/MonacoDeck/models` on Linux and `%APPDATA%\Bavarian Builders\MonacoDeck\models` on Windows.

**Droid models:** URDF folders (see [`apps/models`](../models/)): the app shows the model the droid names (D-O without a droid), from your models folder first, then the ones that come with the app (D-O, BB-8, R2-D2 -- simple shapes). Settings, Display lists them all; choose one there for the droid in use (kept with its setup, so each droid shows its own; "Automatic" is the droid's announced model, with a generic one for its droid type as fallback), or a single OBJ or STL file (it turns as a whole). CAD models of the droids are not part of this repository; see [`apps/models/README.md`](../models/README.md) for building your own. `python3 tools/export_obj.py <path>/Attic/DODroid/sim/do-model.js "<models folder>/D-O.obj"` converts the browser simulation's D-O into a single OBJ file.

## Build

- **macOS:** `brew install sdl3`, then `make`. Besides the program `MonacoDeck` this makes **Monaco Deck.app**, an app bundle with the Bavarian Builders logo as its icon and the droid models inside: double-click it, or drag it into Applications. (Signed ad hoc: it runs on the Mac it was built on; other Macs would need it signed with a Developer ID.)
- **Linux (Fedora):** `sudo dnf install SDL3-devel systemd-devel gcc-c++ make`, then `make`. Other distributions: the SDL3 development package, libsystemd's (for Bluetooth LE through BlueZ; without it the app builds without BLE) and a C++17 compiler.
- **Windows:** in an [MSYS2](https://www.msys2.org) UCRT64 shell, `pacman -S make git vim mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-sdl3 mingw-w64-ucrt-x86_64-pkgconf`, then `make`: `MonacoDeck.exe`, with the logo as its icon. No Bluetooth LE on Windows yet; Wi-Fi and a satellite transceiver on a COM port work.
- **Bazzite (ROG Ally, Steam Deck):** see below.

`make check` runs headless end-to-end tests against `apps/MonacoHostTools/monaco_rx` over loopback: pairing, mappings and parameters, and the droid's model with a stored pairing when the droid comes up after the Deck.

## Run

```
./MonacoDeck                       # as chosen in the settings (default: UDP on the LAN)
./MonacoDeck --loopback            # UDP on this computer only, e.g. with monaco_rx for testing
./MonacoDeck --sat /dev/cu.usbmodem2101   # ESP-NOW droids through a SatBridge (also in the settings)
./MonacoDeck --windowed            # in a window (default: full screen, except on macOS)
```

**Network or SatBridge:** over the network (UDP), the droid must be on the same Wi-Fi as the handheld. A **SatBridge** -- a small ESP32 board (e.g. Seeed XIAO ESP32-S3/C3) running [`apps/SatBridge`](../SatBridge/), plugged into the handheld's USB -- brings ESP-NOW to it instead: the range of the Monaco remotes, no network needed, and it reaches every ESP-NOW droid. A Monaco remote can be the bridge too (with a Monaco Remotes firmware that has bridge mode): pick its protocol and channel, and the app switches it into bridge mode (`rss satbridge <radio> [<channel>]`) when it connects. **Bluetooth** (Monaco over BLE, or `--ble`): no network and no extra hardware, but shorter range than ESP-NOW.

**Channels:** for a flaky link, Settings, Droids, **Channels...** (next to the setup in use) opens a window that shows how busy each radio channel is, like the Monaco remotes' Channel... meter. **Measure** measures once (the link pauses for about a second); click a bar, then **Switch to channel N** moves the link there, with the paired droid (if the droid doesn't arrive, both stay on the old channel; the new channel is kept with the setup). The window stays open beside the stage while you drive. It works through a satellite transceiver on ESP-NOW or XBee (API mode), whose firmware is 1.1.1 or later (SatBridge, or a Monaco remote as the bridge). Over Wi-Fi the computer's network sets the channel and over Bluetooth LE there is none to pick, so the button is greyed out there and says why.

**Droid setups:** like the Monaco remotes, the Deck keeps a setup per droid -- how to reach it (Wi-Fi, Bluetooth, a satellite transceiver with its USB port, protocol and channel, Droid Depot, Sphero, a plugin's transport with its settings), the pairing and, for commercial droids, the mappings. Settings, tab "Droids": "New droid..." picks the transport, searches, pairs and names the setup; the list switches between setups, and the setup in use can be renamed, copied, unpaired or deleted. Everything is stored right away, so after a restart the droid is still paired. See [`doc/menu-structure.md`](doc/menu-structure.md). Setups of older versions' transports are made from their pairing files on the first start.

Other options: `--if <ip>` picks the UDP interface, `--name <node name>` sets the name the droid sees (default "Handheld"). `--headless --pair <droid> --seconds <n>` runs without a window and sends a test signal (for scripts and tests). In window mode, `--pair <droid>` pairs at start, `--demo` drives the sticks with a test signal instead of the gamepad, and `--screenshot <file.bmp>` saves the window after `--screenshot-after` seconds (default 5); `--model <file>` shows that model (without saving the choice), `--settings droids|mappings|parameters|actions|telemetry|display|global` opens the settings window on that tab, `--skin <folder>` uses that skin for every droid (not saved). `--skin-check <folder>` reads a skin, prints its problems and exits (1 if it has any). `--plugins <folder>` also loads the plugins there, `--plugin-list` prints what was loaded or refused and exits, `--transport <plugin>/<transport> [--set <key>=<value>]` drives through a plugin's transport ([doc/plugins.md](doc/plugins.md)). The environment variable `MONACO_PREF_DIR` makes it use another settings folder (tests, screenshots). `--config-test` (headless, with `--pair`) changes a mapping and some parameters on the droid, checks the read-back and restores them -- `make check` runs it against `monaco_rx`, whose example parameters cover every type.

## On a handheld with Bazzite

Bazzite's system image is read-only; build in a distrobox (preinstalled). The box shares your home folder, the display, the network and the gamepad with the system. In Desktop Mode, open a terminal (Konsole):

```
distrobox create --name bbr --image registry.fedoraproject.org/fedora-toolbox:42
distrobox enter bbr
sudo dnf install -y SDL3-devel systemd-devel gcc-c++ make git python3
git clone https://github.com/bjoerngiesler/BBRemotes.git ~/BBRemotes
cd ~/BBRemotes/apps/MonacoDeck
make && make check
./MonacoDeck                    # try it in Desktop Mode first
```

Copy model files (e.g. `D-O.obj` and `D-O.mtl`) into `~/.local/share/Bavarian Builders/MonacoDeck/models/`.

For Game Mode, make a start script, e.g. `~/bbr-transmitter.sh`, and make it executable (`chmod +x`):

```
#!/bin/sh
exec distrobox enter bbr -- "$HOME/BBRemotes/apps/MonacoDeck/MonacoDeck"
```

Then in Steam (Desktop Mode): Games > Add a Non-Steam Game > Browse > the script. In Game Mode, set its controller layout to plain "Gamepad" so Steam Input doesn't turn a stick into a mouse. If "Search for droids" finds nothing on the LAN, check the firewall (`sudo firewall-cmd --list-all`): the transmitter uses UDP port 7701 (multicast group 239.255.66.82) and its own unicast port, 7710 (or the next free one up to 7719, if another Monaco program on the same computer has it).

SatBridge on Bazzite: the USB serial port (`/dev/ttyACM0`, listed by its name from `/dev/serial/by-id/`) belongs to the group `dialout`. If the Droids tab says it can't open the port, add yourself to that group -- on Bazzite (Fedora Atomic) the group must be copied into `/etc/group` first -- then log out and in:

```
grep -E '^dialout:' /usr/lib/group | sudo tee -a /etc/group
sudo usermod -aG dialout $USER
```

## Controls

The handheld is a Monaco remote **pair**: one half is the **primary** remote, the other the **secondary** ([Primary and secondary](../../README.md#primary-and-secondary)). By default the left half is primary; "Right side is primary" in Settings > Mappings swaps them, for left-handers. The main screen says which side is which (the primary in orange). Droid mixes address the secondary's axes as `SECONDARY_ADD + n`; the Mappings tab shows axes as "P ..." and "S ...". The orientation always goes with the primary. Buttons are P1-P8 on the primary half and S1-S8 on the secondary. Buttons 1-4 sit where A, B, X, Y sit: 1 bottom, 2 right, 3 left, 4 top. Buttons 6-8 are the three a Monaco remote has at the top. The table shows the default, the left half primary; with the right side primary the two columns swap. Start sends nothing to the droid: it is part of the E-stop combo (L1 + R1 + Start). L5 and R5 send nothing either -- they are there for actions (Settings > Actions, "Paddle"), and so are L4 and R4: a paddle with an action no longer sends its button.

| Control | Primary (left half) | Secondary (right half) |
|---|---|---|
| Left stick, click (L3) | JoyH (0), JoyV (1), BtnJoy (15) = P5 | |
| Right stick, click (R3) | | JoyH, JoyV, BtnJoy = S5 |
| D-pad down, right, left, up | Btn1-4 (11-14) = P1-P4 | |
| A, B, X, Y | | Btn1-4 = S1-S4 |
| L1, L2 (pulled past halfway), L4 (upper left back paddle) | BtnL (16), BtnR (17), BtnConf (18) = P6-P8 | |
| R1, R2, R4 | | BtnL, BtnR, BtnConf = S6-S8 |
| Handheld orientation (gyro + accelerometer) | RotR (2), RotP (3), RotH (4) | |
| On-screen sliders beside each stick | Pot1 (8), Pot2 (9) | Pot1, Pot2 |

The orientation comes from the gamepad's motion sensors (Steam Deck; ROG Ally when its controller shows up with sensors, e.g. through Bazzite's handheld daemon): roll and pitch from gravity, heading from the gyro, starting at 0. "No IMU" on the main screen means the controller has no sensors SDL can read. Acceleration isn't sent (neutral). The sliders keep their values like real pots; drag them with a finger. The labels on the main screen (stick titles and values, the eight buttons) depend on the droid's mappings: set them in the settings, tab "Display".

**View/Back** (or `C`, or clicking the droid name) opens the settings window:

- **Droids:** the droid setups (see above): the one in use (pair, unpair, rename, copy, disconnect; for a satellite transceiver also its port and channel, for a plugin transport its settings), all setups to switch between, "New droid..." and delete. The app connects with the setup in use at start.
- **Mappings:** which side is primary, and the droid's inputs and the receiver-side mix that feeds each one -- axis, 5-point curve (presets or per point), optional second axis added or multiplied. The plot shows where the controls are right now, computed exactly as when sending. "Apply to droid" sends the mix and reads it back to confirm.
- **Display:** full screen on/off (also F11 or Alt+Enter; saved), the main screen's layout (see below), the skin (for the droid in use, and your default skin; see above), which 3D model the stage shows, the droid's camera (see above), and the plugins (see above).
- **Actions:** the droid's actions (doors, arms, routines) by group: fire, switch or hold them here; "Pin" puts one in the Actions box at the bottom of the main screen, "Paddle" on one of the Steam Deck's back buttons (L4, L5, R4, R5). Both are kept per droid setup. Only the transmitter that drives the droid can fire actions.

**Animated droid models:** unless a model file is chosen in the Display tab, the stage shows the URDF model the droid names (model query after pairing; `DO` if it names none), animated from the droid's telemetry through the model's bindings: extended telemetry where it streams, base telemetry (attitude, speed) otherwise, and a preview from the sticks without any. Models are looked up in the app's model folder (`<settings>/models/<name>/model.urdf` -- your own, e.g. with real meshes), then next to the program (`models/`) or in [`apps/models`](../models/) of the source tree. See [`apps/models/README.md`](../models/README.md) and [Droid Models and Telemetry](../../doc/Droid%20Models%20and%20Telemetry.md).
- **Keep driving while this window is open** (Parameters and Telemetry tabs, on by default): the droid keeps getting your input, so you can tune parameters while driving; the window then works by touch or mouse. Off: the gamepad navigates the window and the droid gets neutral values.
- **Telemetry:** the droid's type and model, its base telemetry (speed, pitch, roll, heading, battery), and its extended telemetry stream: rate off/10/25/50/100 Hz (saved), statistics (frames/s, completeness, packets/s), and every channel's live value. Droids on XBee send base telemetry only.
- **Parameters:** the droid's parameter groups, with a widget per type (slider for bounded numbers, checkbox, text, hidden text for secrets; read-only ones greyed out). A value goes to the droid when you finish editing it; "Save on droid" makes the changes permanent.

**Main screen layout** (Settings > Display, "Main screen"; `--layout auto|gamepad|mouse`):

- **Gamepad** (by default while a gamepad is connected, e.g. on the Steam Deck): the controls are in your hands, so the screen shows them small, only to show that they register -- each stick with its pots, and the buttons as labelled chips (L1-L5, R1-R5, Start, D-pad, A B X Y) that light up. The pots stay touch-sized, as the gamepad has none. The pinned actions get large touch buttons along the bottom.
- **Mouse or touch** (without a gamepad): the on-screen sticks and buttons are the input -- drag, click, tap -- with a smaller Actions box below them.

Actions box: pressing a button fires a trigger or switches a toggle (lit while on); a hold runs while pressed. A badge shows the paddle that does the same.

While it is open, the gamepad steers the menu and the droid gets neutral values. Without a gamepad: WASD = left stick, arrow keys = right stick, 1-4 = A/B/X/Y. With the mouse (or a finger on a touch screen) on the drive screen: drag a stick (it springs back when let go) or a pot, click and hold a button (L1, LS, R1, RS, Start and the eight buttons at the bottom).

**Safety:** if the UI stops delivering input for more than 200 ms, the transmitter sends neutral values (sticks centered, buttons released) instead of the last command.

## Trying it out without a droid

```
cd ../MonacoHostTools && make
./monaco_rx MyDroid                            # terminal 1: a receiver on this computer
../../apps/MonacoDeck/MonacoDeck --loopback   # terminal 2: View/C -> Droids -> search -> pair MyDroid
```

Or watch it in the remote viewer: `./monaco_simbridge --loopback`, open [`viewer.html`](../MonacoHostTools/viewer.html), and pair the transmitter (`--loopback`) with "SimBridge" -- it shows up as the left (primary) remote.
