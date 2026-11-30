# Testing the BBRemotes Transmitter

The Transmitter turns a Steam Deck or ROG Ally into a droid remote. Without a droid, a Mac (or Linux PC) stands in for it: `monaco_simbridge` receives what the Transmitter sends and passes it to a browser page, either the remote viewer or a droid simulation.

```
Transmitter (Steam Deck / ROG Ally)  --Wi-Fi or Bluetooth-->  monaco_simbridge (Mac)  -->  viewer.html or a simulation (browser)
```

Start with Wi-Fi. Bluetooth is brand new and still being tested.

## What you need

- A **Steam Deck or ROG Ally** (Bazzite). Any other Linux PC with a gamepad works too.
- A **Mac** with the Xcode command line tools (`xcode-select --install` in Terminal) and git.
- For Wi-Fi: both devices on the **same Wi-Fi network**. Guest networks often block traffic between devices.
- For Bluetooth: Bluetooth switched on on both devices.
- Optional: the **droid simulations** (D-O, BB-8), sent separately.

## 1. Transmitter on the handheld

1. Switch to **Desktop Mode**.
2. Download `bbremotes-linux-x86_64.tar.gz`:
   - a released version from https://github.com/bjoerngiesler/BBRemotes/releases;
   - or the newest build: https://github.com/bjoerngiesler/BBRemotes/actions, click the newest "Build" run, then "bbremotes-linux-x86_64" under Artifacts. This needs a GitHub login and comes as a zip around the tar.gz.
3. Extract it: in the file manager, right-click it and choose "Extract".
4. Start `bbr_transmitter` from the extracted folder by double-clicking it.
   - To see what it prints, open a terminal (Konsole) in the folder and run `./bbr_transmitter --windowed`.
   - If it doesn't start, make it executable first: `chmod +x bbr_transmitter`.
5. For Game Mode:
   - In Steam, choose Games > Add a Non-Steam Game > Browse and select `bbr_transmitter`.
   - Then set its controller layout to plain **"Gamepad"**, so Steam Input doesn't turn a stick into a mouse.

The app starts in full screen. F11 switches to a window, if a keyboard is attached.

## 2. SimBridge on the Mac

In Terminal:

```
git clone https://github.com/bjoerngiesler/BBRemotes.git
cd BBRemotes/examples/MonacoHostTools
make
./monaco_simbridge           # over Wi-Fi
./monaco_simbridge --ble     # or over Bluetooth
```

- macOS asks once for a permission for Terminal: **Local Network** for Wi-Fi, **Bluetooth** for `--ble`. Allow it.
- If you missed the question, go to System Settings > Privacy & Security, then Local Network or Bluetooth.
- `Ctrl-C` stops it.
- Later updates: `git pull` and `make`.

## 3. Viewer or simulation

- **Viewer:** run `open viewer.html` in the same folder. It shows everything the Transmitter sends:
  - the left remote's sticks, buttons and triggers;
  - the droid's inputs after mixing;
  - the packet rate.
- **Simulation:** open `DO-Drive-Simulation.html` or `BB8-DriveSimulation.html` in the browser and click **"Network remote"**.

Both connect to `monaco_simbridge` by themselves.

## 4. Connect

1. In the Transmitter, press **View** (the button left of the screen on the Deck) to open the settings, tab **Connection**.
2. Choose **Network (Wi-Fi)** or **Bluetooth**, whichever `monaco_simbridge` uses.
3. Choose **Search for droids**. "SimBridge" shows up; over Bluetooth it's "SimBridg", since names are cut to 8 characters there.
4. Choose **Pair**.
5. Close the settings with View.

Now drive:
- **Left stick:** driving.
- **Right stick:** the head.
- **A, B, X, Y:** sounds and actions.

The viewer or the simulation follows. Next time, both remember each other: start both, and they connect without pairing.

## Optional: SatBridge (ESP-NOW)

A SatBridge is a small ESP32 board on the handheld's USB port that brings ESP-NOW to it, the radio of the Monaco remotes and most droids: longer range than Wi-Fi or Bluetooth, and no network needed.

This only makes sense with something on ESP-NOW at the other end, normally a droid. D-O doesn't work with it yet: it runs on XBee for now. Until then, two bridges can stand in for the droid:

```
Transmitter --USB--> bridge 1 --ESP-NOW--> bridge 2 --USB--> monaco_simbridge --sat (Mac) --> viewer.html
```

**The bridges:**
- A Seeed XIAO ESP32-S3 or C3 with `examples/SatBridge` from the BBRemotes repository, flashed with PlatformIO: `pio run -t upload` in that folder.
- A Monaco remote (left or right), on USB. It needs a NewRemote firmware with bridge mode (the `rss satbridge` command; in the works). The Transmitter switches it into bridge mode itself: choose "Monaco remote, ESP-NOW" (or the radio you need) under "Bridge", and a channel if not the default.

**Serial port permission on the handheld:** the bridge's USB serial port belongs to a group that the user isn't in by default. If the Transmitter says "Could not open ...: Permission denied", fix that once, then log out and in again (on the Steam Deck: restart):
- Steam Deck (SteamOS), group `uucp`: `sudo usermod -aG uucp deck`. If `sudo` asks for a password nobody has set: set one with `passwd` first.
- ROG Ally (Bazzite), group `dialout`:
  ```
  grep -E '^dialout:' /usr/lib/group | sudo tee -a /etc/group
  sudo usermod -aG dialout $USER
  ```

**Steps:**
1. On the Mac, with bridge 2 plugged in: `./monaco_simbridge --sat /dev/cu.usbmodem...`. `ls /dev/cu.usbmodem*` shows the name. If bridge 2 is a Monaco remote, add `--sat-bridge espnow` (and `--sat-channel <n>` for a channel other than the default).
2. In the Transmitter: settings, tab Connection, **SatBridge (USB radio)**, pick bridge 1 from the list, and under "Bridge" what it is.
3. Then **Search for droids**, pair, and drive, as above.

## If something doesn't work

- **Search finds nothing over Wi-Fi:**
  - Check that both are on the same network, and that Terminal has the Local Network permission on the Mac.
  - The traffic uses UDP port 7701 (multicast group 239.255.66.82) and ports 7710 and up. On Bazzite the firewall may block that: `sudo firewall-cmd --list-all`.
- **Search finds nothing over Bluetooth:**
  - Check that Bluetooth is on, and that Terminal has the Bluetooth permission on the Mac.
  - Only one Bluetooth program at a time can run on the Mac.
- **Please send back:**
  - the Terminal output of `monaco_simbridge`;
  - the Transmitter's output: start it with `./bbr_transmitter --windowed > transmitter.log 2>&1` and send `transmitter.log`;
  - a description of what you did and what happened.
