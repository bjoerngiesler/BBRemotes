# Monaco Remotes

Firmware for the Monaco remotes: a pair of handheld remotes, left and right, that drive Monaco droids and
commercial droids (Droid Depot, Sphero). The left remote has the display and the menus, talks to the droid, and
forwards the right remote's sticks and buttons with its own. The right remote talks only to the left one.

For the droid the two are not left and right but a **primary** and a **secondary** remote
([Primary and secondary](../../README.md#primary-and-secondary)): by default the primary drives and the
secondary does the dome. The left remote is primary out of the box; for left-handers, Remotes... > Primary
makes it the right one. Button modes and actions stay with the role, so whatever P1 did, it still does. The
buttons are named by role: P1-P4 and PJoy on the primary, S1-S4 and SJoy on the secondary.

Soldering and assembling the remotes from the kit: [Building the hardware](doc/building-the-hardware.md).

This page walks through using the remotes: the controls, the first setup, pairing, mixes and parameters. Building
your own droid for them is in the main [README](../../README.md); how the protocol works is in
[doc/Protocol.md](../../doc/Protocol.md).

## Flashing

Both remotes run the same firmware. At start, each one detects from its wiring whether it is the left or the
right remote (the USB console says which).

```
cd apps/MonacoRemotes
pio run -e remote -t upload
```

The display board on the left remote comes pre-flashed and never needs flashing; its firmware's source is in
[`display/`](display/) for reference.

**Password at build time (optional).** A file `bbr_password.txt` next to [`platformio.ini`](platformio.ini),
with the password on its first line, compiles it into the firmware as the remotes' default password. Git ignores
the file. Without it, the remotes start without a password and you set it on the remote (see below).

## Controls

| On the main screen | |
|---|---|
| Confirm | open the menu |
| Confirm, long press | lock or unlock the face buttons |
| Both top buttons + Confirm | **E-stop**: the droid stops and stays stopped until it is cleared: on the droid, or with the droid's menu > Clear E-Stop if the droid allows that (D-O does) |

**What goes to the droid.** Buttons 1-4 and the joystick click (P1-P5, S1-S5) go to the droid from both
remotes, unless an action is assigned to them. The three top buttons (left, right, Confirm) are buttons 6-8 for
the droid (P6-P8 or S6-S8, by the remote's role): the right remote always sends them; the left remote sends them
only while its face buttons are locked, because unlocked they work its menu -- whichever of the two is primary.

| In menus and dialogs | |
|---|---|
| Left top button | up / previous field |
| Right top button | down / next field |
| Encoder (the dial) | scroll; change a value or a character |
| Confirm, or right top button long press | select |
| Left top button, long press | back / cancel |

**Typing text** (names, passwords): Left/Right move the cursor, the encoder changes the character under it.
Passwords can use every printable character; spaces at the end are dropped. To finish, move to OK -- Left from
the first character goes to Cancel, then OK -- and press Confirm.

## The main screen

The main screen shows the droid's telemetry when the droid sends it: overall, battery, drive and servo status, the drive mode and the speed. The bottom bar
has a signal display for the right remote ("R") and for the droid ("D"). The bars show how well each link works.
The letter "D" shows the droid's state: white all OK, black on yellow something degraded (for example a low
battery), black on red an error or a latched E-stop, grey no telemetry. After 2 seconds without telemetry the
readout is cleared and "D" turns grey. While the droid's E-stop is latched, the top bar shows a red "E-STOP".

## First setup: password and pairing the remotes

Pairing needs a password: a remote pairs only with remotes and droids that have the same one. It never goes
over the air; only proof that both sides know it. Up to 32 characters; the remote warns below 10.

1. **Left remote:** Remotes... > Password... and enter it.
2. **Right remote:** it has no display, so it needs the password before the first pairing in one of two ways:
   - the same `bbr_password.txt` at build time (see Flashing), or
   - over USB, in a serial monitor at 115200 baud (`pio device monitor -b 115200`): `rss password <password>`.

   Once the remotes are paired, the left remote keeps the right one in step: a password changed on the left
   goes to the right by itself.
3. **Left remote:** Remotes... > Pair remote..., wait for the search, select the right remote.

The remotes talk to each other over **XBee**. Pairing is protected by the password; the traffic between them is
not encrypted yet (see [doc/Security.md](../../doc/Security.md)). After updating from 1.0.0, where the link was
ESP-NOW, pair the remotes once more.

## The menu

```
<droid setup>...         the droid in use ("New droid..." if none is paired)
    Mixing...            which remote axis drives each of the droid's inputs, and how
    Parameters...        the droid's settings (Monaco droids)
    Clear E-Stop         clear a latched E-stop, if the droid allows it (Monaco droids)
    Channel...           move the droid and the remote to another radio channel
    Info...              transport, channel, all paired nodes
    Rename...
    Unpair...
Actions...               the droid's actions (doors, arms, routines), by group (Monaco droids)
    <group>...           OK fires a trigger, switches a toggle; a hold runs while OK is held down
    On buttons...        put an action on a button of the primary or the secondary remote
Droids...                all stored setups: select one to switch to it
    New droid...         pick the transport, search, pair, name the setup
    Copy...
    Delete...
Remotes...
    Primary: Left        which remote is primary; select to swap (for left-handers)
    Button Mode...       per button of either remote: immediate, toggle, incremental rotation / translation
    LED Brightness...
    Joystick Deadband...
    Password...          the default password (see above)
    Channel...           the remotes' own radio channel
    Parameters...        the right remote's settings
    Pair remote... / Unpair <remote>...
```

The full tree, with icons and what each entry does in special cases, is in
[doc/menu-structure.md](doc/menu-structure.md).

## Pairing a droid

1. Droids... > New droid... and pick the transport: **XBee**, **ESP-NOW**, **UDP** (Wi-Fi), **Droid Depot** or
   **Sphero**.
2. The remote searches and lists the droids it found ("None found": is the droid on, on the same transport, and
   for ESP-NOW and XBee within reach?). Droids marked `*` are paired already.
3. Select the droid. If it has another password than the remote's default (another builder's droid), the remote
   says so and asks for that droid's password, for this pairing only.
4. Name the setup (the droid's name is proposed).

Messages you may see: "Droid firmware too old" or "Update this remote" (the two speak different protocol
versions: update the one named), "Droid has no password" (the droid was built without one).

**Setups.** A setup is everything the remote keeps about one droid: transport, channel, pairing and mixes. It is
stored as soon as it changes, so there is no Save, and after switching the remote off the droid is still paired.
Droids... switches between setups; the current one is green.

An XBee droid shares the remotes' own XBee link ("default"), so the remote keeps one XBee droid at a time. Droids
on other transports each get a setup of their own.

## Mixes

A mix says which remote axis drives one of the droid's inputs, and how. Monaco droids store their mixes
themselves and come with defaults; the remote shows and changes them. For commercial droids the remote does the
mixing.

The droid's menu > Mixing... lists the droid's inputs (a `*` marks inputs with a mix). Selecting one shows its mix as a
block diagram: two chains, each an **axis** and a **curve**, combined by the **mix** operation into the input's
live value.

- **Axis:** pick one of the remote's axes from a list (stick `JoyH`/`JoyV`, orientation `RotR`/`RotP`/`RotH`,
  acceleration, the pots, the buttons ...), or `-` for none.
- **Curve:** how the axis value maps to the input. Presets (linear, centred or positive, normal or inverted,
  zero), or five points of your own: Confirm on a point, then Left/Right change it by 5 (long press 25), the
  encoder by 1.
- **Mix:** none (`=`, only chain 1), add (`+`) or multiply (`x`).

The live value at the bottom follows the remote as you move it. **OK** (or a long press on Confirm anywhere)
stores the mix and sends it to the droid; **Cancel** discards the changes. Nothing reaches the droid before OK.
If the new mix would move a drive input with the sticks at rest, the remote asks first.

## Actions

Actions are the droid's functions that aren't driving: open a door, extend an arm, play a routine. The droid
defines them (`bb::rmt::Receiver::actions()`), the remote reads them when you open Actions...

- **Trigger** (lightning bolt): fires when OK goes down. **Toggle** (switch): OK switches it on or off; the
  icon shows its state. **Hold** (arrow on a button): runs while OK is held down, stops when you let go.
- The entry says what happened for a moment: "done", "on"/"off", "running", or "refused". Refused: another
  remote drives the droid (hold any button for 2 s to take over), the link is down, or the E-stop is latched.
- **On buttons...** puts an action on P1-P4, PJoy, S1-S4 or SJoy: buttons 1-4 or the stick button of the
  primary or the secondary remote. The button then does
  the action -- triggers and toggles when pressed, holds while held -- and no longer goes to the droid as a
  button. Its incremental rotation or translation, if it had one, is taken off it. Assignments are stored by
  name ("Group/Name"), so they work with every droid that has an action of that name; with a droid that
  doesn't, the button works as usual.

## Parameters

The droid's menu > Parameters... reads the droid's settings over the radio, grouped as the droid defines them (for
example "Drive" with its maximum speed). Selecting a parameter opens it: Confirm on the value, then Left/Right
change it by one step (long press ten steps), the encoder by one step; on/off values toggle. OK sends it to
the droid, which uses it right away and stores it.

Remotes... > Parameters... does the same for the right remote.

## The USB console

Each remote has a console on its USB port (115200 baud, e.g. `pio device monitor -b 115200`). The remote's own
commands start with `rss`; the full list is the `HELP` text in [RemoteSubsys.cpp](src/RemoteSubsys.cpp). Some
useful ones:

| Command | |
|---|---|
| `rss password [<password>]` | show whether a password is set, or set it |
| `rss list`, `rss info current` | stored setups; the current one with its paired nodes |
| `rss discover current`, `rss pair current <name> [<password>]` | search and pair without the menu |
| `rss params list`, `rss params set <group> <name> <value>`, `rss params save` | this remote's parameters |
| `rss linkstats` | packets from the right remote received / missed |
| `rss spectrum current` | how busy each radio channel is |
| `rss satbridge {xbee\|espnow\|ble\|udp} [<channel>]` | bridge mode for [Monaco Deck](../MonacoDeck/README.md), until power cycle |

## Troubleshooting

- **The remotes don't pair:** both need the same password. The right remote has none until you set it (USB or
  `bbr_password.txt`); the left remote's menu can't reach it before they are paired.
- **A droid doesn't show up:** same transport? For ESP-NOW and XBee, the droid can be on another channel: the
  search covers all channels where the transport allows it.
- **Pairing fails with "Droid uses another password":** enter that droid's password when asked, or set the same
  default password on the droid (its builder's `bbr_password.txt`).

Open items for developers are in [NOTES-handoff.md](NOTES-handoff.md).
