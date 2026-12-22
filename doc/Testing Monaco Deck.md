# Testing the Monaco Deck

Monaco Deck turns a Steam Deck or ROG Ally into a droid remote. Without a droid, a Mac (or Linux PC) stands in for it: `monaco_simbridge` receives what Monaco Deck sends and passes it to a browser page, either the remote viewer or a droid simulation.

```
Monaco Deck (Steam Deck / ROG Ally)  --Wi-Fi, Bluetooth or XBee-->  monaco_simbridge (Mac)  -->  viewer.html or a simulation (browser)
```

## The tests

Please go through these in order. Each one builds on the one before.

| # | Path | What you see |
|---|------|--------------|
| 1 | Monaco Deck --Wi-Fi--> SimBridge --> **viewer** | sticks, buttons and packet rate in the browser |
| 2 | Monaco Deck --Wi-Fi--> SimBridge --> **D-O simulation** | D-O drives |
| 3 | Monaco Deck --USB-C--> Monaco remote --**Bluetooth**--> SimBridge --> viewer or simulation | as in 1 or 2 |
| 4 | Monaco Deck --USB-C--> Monaco remote --**XBee**--> Monaco remote --USB--> SimBridge --> viewer or simulation | as in 1 or 2 |
| 5 | Optional: Monaco Deck --Bluetooth (the handheld's own)--> SimBridge | as in 1 or 2 |
| 6 | Optional: Monaco Deck --USB--> SatBridge board --ESP-NOW--> SatBridge board --USB--> SimBridge | as in 1 or 2 |

For each test, please note: did it work, the packet rate the viewer shows (it should be about 25/s), how the driving feels (smooth, laggy, stuttering), and anything odd. See "Please send back" at the end.

## What you need

- A **Steam Deck or ROG Ally** (Bazzite). Any other Linux PC with a gamepad works too.
- A **Mac** with the Xcode command line tools (`xcode-select --install` in Terminal) and git.
- For Wi-Fi: both devices on the **same Wi-Fi network**. Guest networks often block traffic between devices.
- For Bluetooth: Bluetooth switched on on the Mac.
- For tests 3 and 4: **two Monaco remotes** (left and right) with a Monaco Remotes firmware that has **bridge mode**, both the same version (ask for it along with this guide), and a USB-C cable for each. The Steam Deck has only one USB-C port, so a USB-C hub (or dock) is handy if it needs charging at the same time.
- The **D-O simulation** (`DO-Drive-Simulation.html`), sent separately.

## Setup

### Monaco Deck on the handheld

1. Switch to **Desktop Mode**.
2. Download `bbremotes-linux-x86_64.tar.gz` (you will get a link, or):
   - a released version from https://github.com/bjoerngiesler/BBRemotes/releases;
   - or the newest build: https://github.com/bjoerngiesler/BBRemotes/actions, click the newest "Build" run, then "bbremotes-linux-x86_64" under Artifacts. This needs a GitHub login and comes as a zip around the tar.gz.
3. Extract it: in the file manager, right-click it and choose "Extract".
4. Start `MonacoDeck` from the extracted folder by double-clicking it.
   - To see what it prints, open a terminal (Konsole) in the folder and run `./MonacoDeck --windowed`.
   - If it doesn't start, make it executable first: `chmod +x MonacoDeck`.
5. For Game Mode:
   - In Steam, choose Games > Add a Non-Steam Game > Browse and select `MonacoDeck`.
   - Then set its controller layout to plain **"Gamepad"**, so Steam Input doesn't turn a stick into a mouse.

The app starts in full screen. F11 switches to a window, if a keyboard is attached. `VERSION.txt` in the folder says which build you have.

### SimBridge on the Mac

Either download `bbremotes-macos-universal.zip` from the same release, unpack it and use `monaco_simbridge` from it (`README-macOS.txt` there says how to get past macOS's first-start check), or build it. (On a Windows PC: `monaco_simbridge.exe` from `bbremotes-windows-x86_64.zip`, in a Command Prompt in that folder; Wi-Fi only, as Bluetooth LE isn't there on Windows yet.) In Terminal:

```
git clone https://github.com/bjoerngiesler/BBRemotes.git
cd BBRemotes/apps/MonacoHostTools
make
```

- `./monaco_simbridge --help` lists all options. Each test below gives the exact command.
- macOS asks once for a permission for Terminal: **Local Network** for Wi-Fi, **Bluetooth** for `--ble`. Allow it.
- If you missed the question, go to System Settings > Privacy & Security, then Local Network or Bluetooth.
- `Ctrl-C` stops it. Only one `monaco_simbridge` can run at a time.
- Later updates: `git pull` and `make`.

### Monaco Deck's Droids tab

Press **View** (the button left of the screen on the Deck) to open the settings, tab **Droids**. The Deck keeps a **setup** per droid: how to reach it, and the pairing.

- **New droid...** asks how to reach the droid: **Wi-Fi**, **Bluetooth**, **Satellite transceiver...** (a USB radio: then pick its port and protocol, and the channel for a Monaco remote), **Droid Depot** or **Sphero**. The Deck then searches; choose **Pair** next to the one you want, and confirm the name. Close the settings with View.
- The list below shows all setups: select one to switch to it. The app starts with the one used last.
- Next time, both remember each other: start both, and they connect without pairing.
- If the tab says "Paired with SimBridge" but nothing moves, choose **Unpair**, then **Search for droids** and pair again.

Driving:
- **Left stick:** driving.
- **Right stick:** the head.
- **A, B, X, Y:** sounds and actions.

## Test 1: Wi-Fi to the viewer

1. On the Mac: `./monaco_simbridge`
2. In the same folder: `open viewer.html`. It connects to `monaco_simbridge` by itself and shows everything Monaco Deck sends:
   - the primary remote's sticks, buttons and triggers (by default the Deck's left half);
   - the droid's inputs after mixing;
   - the packet rate.
3. In Monaco Deck: Droids, New droid..., **Wi-Fi**, pair with **"SimBridge"**.
4. Move the sticks, press buttons, pull the triggers. The viewer follows.
5. Also try: quit Monaco Deck and start it again. It should reconnect without pairing.

## Test 2: Wi-Fi to the D-O simulation

1. Keep `monaco_simbridge` from test 1 running (or start it again).
2. Open `DO-Drive-Simulation.html` in the browser and click **"Network remote"**.
3. Drive D-O with Monaco Deck. The viewer can stay open at the same time.
4. Also try the settings tab **Mappings**: which stick moves what, with a curve per input. "Apply to droid" sends a change to SimBridge, and D-O should then react accordingly.

## Test 3: Bluetooth through a Monaco remote

The remote on the handheld's USB-C port acts as a bridge: it takes what Monaco Deck sends over USB and passes it on over its own radio, here Bluetooth.

```
Monaco Deck --USB-C--> Monaco remote (bridge, Bluetooth) --Bluetooth--> monaco_simbridge --ble (Mac)
```

1. Serial port permission on the handheld, once: see "Serial port permission" below.
2. On the Mac: `./monaco_simbridge --ble`
3. Plug a Monaco remote into the handheld (USB-C).
4. In Monaco Deck: Droids, New droid..., **Satellite transceiver...**, pick the remote's port from the list (Refresh if it's missing), protocol **"Monaco remote with Bluetooth LE"**, then **Search for droids**. The status line says "Starting the bridge..." and then "SatBridge ...".
5. Search for droids, pair with **"SimBridg"** (names are cut to 8 characters over Bluetooth), and drive.

**Bridge mode lasts until the remote is switched off.** A remote in bridge mode ignores a request for another radio or channel and keeps the one it started with. So before switching the radio or channel (for example from test 3 to test 4): Disconnect in Monaco Deck, switch the remote off and on (or unplug it, if USB powers it), then pick or make the setup with the new radio or channel (a channel can also be changed in the setup in use).

## Test 4: XBee through two Monaco remotes

Like test 3, but over XBee, with the second remote as the bridge on the Mac's side:

```
Monaco Deck --USB-C--> remote 1 (bridge, XBee) --XBee--> remote 2 (bridge, XBee) --USB--> monaco_simbridge --sat (Mac)
```

1. Plug remote 2 into the Mac. `ls /dev/cu.usbmodem*` shows its name.
2. On the Mac: `./monaco_simbridge --sat /dev/cu.usbmodem... --sat-bridge xbee --sat-channel 26`. It switches the remote into bridge mode and prints a status line from it every 5 seconds, e.g. "SatBridge: Monaco over XBee ch 26, 1072 to serial, ...". The "to serial" count goes up while packets arrive over XBee.
3. Plug remote 1 into the handheld (switch it off and on first if it was the bridge in test 3).
4. In Monaco Deck: Droids, New droid..., Satellite transceiver..., the remote's port, protocol **"Monaco remote with XBee"**, **Channel 26**, Search for droids.
5. Pair with **"SimBridge"**, and drive.

**Both sides must use the same channel.** With channel 0, each remote uses its own stored channel, and those may differ: then nothing gets through, and "to serial" on the Mac stays the same. That's why both commands above set 26.

## Optional test 5: the handheld's own Bluetooth

No remote needed, but a shorter range than the remotes' radios.

1. On the Mac: `./monaco_simbridge --ble`
2. In Monaco Deck: Droids, New droid..., **Bluetooth**. Pair with "SimBridg", drive.

## Optional test 6: SatBridge boards (ESP-NOW)

A SatBridge board is a small ESP32 board, a Seeed XIAO ESP32-S3 or C3 with [`apps/SatBridge`](../apps/SatBridge/) from the BBRemotes repository, flashed with PlatformIO (`pio run -t upload` in that folder). It does what a remote does in bridge mode, on ESP-NOW. Two boards (or a board and a Monaco remote with `--sat-bridge espnow`) stand in for an ESP-NOW droid:

```
Monaco Deck --USB--> bridge 1 --ESP-NOW--> bridge 2 --USB--> monaco_simbridge --sat (Mac)
```

1. On the Mac, with bridge 2 plugged in: `./monaco_simbridge --sat /dev/cu.usbmodem...`
2. In Monaco Deck: Droids, New droid..., Satellite transceiver..., bridge 1's port, protocol **"SatBridge board"**, Search for droids.
3. Search, pair, drive.

## Optional test 7: Droid Depot and Sphero droids (Linux only so far)

Monaco Deck talks to these droids directly over the handheld's Bluetooth, in their own protocols. The mapping is fixed: left stick drives (up/down speed, left/right turn), right stick left/right turns the dome, A/B/X/Y play sounds (Droid Depot) or animations (Sphero R2-D2 and R2-Q5). Sphero's BB-8 and BB-9E have no animations, and their heads have no motor: they turn on the spot when you steer without speed, and standing still, the right stick left/right looks around (the droid turns up to 90 degrees, head and all, and back when you let go; while rolling it does nothing). Pulling back makes BB-8 turn round and roll the other way; BB-9E rolls backwards.

1. Lift the droid off the ground (wheels free) for the first try.
2. Settings (View button), Droids, New droid...: **Droid Depot** or **Sphero**. Sphero droids go to sleep after a while and don't show up asleep: wake one by putting it on its charger and taking it off again (or tapping it).
3. Search: a Droid Depot droid shows up as "DROID", Sphero's droids by their model and four characters: R2-D2 "D2-xxxx", R2-Q5 "Q5-xxxx", BB-8 "BB-xxxx", BB-9E "GB-xxxx". Pair. A BB-8 lights up blue when it is connected; its small back light shows where its rear is: put it down with the back light towards you, as "forward" is where it faced when it woke up (also for BB-9E). The name the Deck proposes for the setup says which droid it is, e.g. "R2-D2 (D2-A1A4)", and the view shows the droid's model in its colours: R2-Q5 black and gold on the R2 model, BB-9E black and silver on the BB-8 model. Pairing a Droid Depot droid takes a few seconds (start-up commands).
4. Drive gently. If forward/back or left/right are swapped, note which. R2-Q5 lowers its third leg first when you start driving (about 1.5 s) and raises it after 3 s standing still; it has no animations yet (its animation command is a different one). On both R2s the D-pad down switches between two and three legs (it stays on three legs until you press again). The rest of the D-pad switches lights: right the next colour (R2 front and back lights, BB-8 body, BB-9E), left the R2 logic displays on/off, up the R2 holoprojector or BB-8's back light on/off.
5. Sphero droids report their battery on connecting. If it is low or critical, or the droid goes to sleep, the Deck says so: charge it. A BB-8 with a critical battery goes to sleep two seconds after connecting and ignores everything.

From a terminal, to see the log: `./MonacoDeck --droiddepot` (or `--sphero`). The pairing is kept; next time the Deck reconnects by itself when the droid is on.

## Serial port permission

For tests 3, 4 and 6: the USB serial port of a remote or bridge belongs to a group that the user isn't in by default. If Monaco Deck says "Could not open ...: Permission denied", fix that once, then log out and in again (on the Steam Deck: restart):

- Steam Deck (SteamOS), group `uucp`: `sudo usermod -aG uucp deck`. If `sudo` asks for a password nobody has set: set one with `passwd` first.
- ROG Ally (Bazzite), group `dialout`:
  ```
  grep -E '^dialout:' /usr/lib/group | sudo tee -a /etc/group
  sudo usermod -aG dialout $USER
  ```

## If something doesn't work

- **Search finds nothing over Wi-Fi:**
  - Check that both are on the same network, and that Terminal has the Local Network permission on the Mac.
  - The traffic uses UDP port 7701 (multicast group 239.255.66.82) and unicast ports 7710 to 7719. On Bazzite the firewall may block that: `sudo firewall-cmd --list-all`.
- **Search finds nothing over Bluetooth:**
  - Check that Bluetooth is on, and that Terminal has the Bluetooth permission on the Mac.
  - Only one Bluetooth program at a time can run on the Mac.
- **"The remote on ... didn't confirm bridge mode":** the remote didn't answer within 10 seconds. Check that it is switched on and has the firmware with bridge mode, then Disconnect and Connect again.
- **Through a remote, search finds nothing:** the remote may still be in bridge mode with another radio or channel from before. Switch it off and on (on both sides for test 4), check the channels, and connect again.
- **"Address already in use" from `monaco_simbridge`:** another `monaco_simbridge` is still running (perhaps in another Terminal window). Stop it first.

## Please send back

- For each test: worked or not, the packet rate, how driving felt, anything odd;
- the Terminal output of `monaco_simbridge`;
- Monaco Deck's output: start it with `./MonacoDeck --windowed > transmitter.log 2>&1` and send `transmitter.log`;
- `VERSION.txt` from Monaco Deck's folder;
- a description of what you did and what happened.
