<p align="center">
  <img src="apps/MonacoDeck/assets/bavarian_builders_logo.png" alt="Bavarian Builders" width="180">
</p>

<h1 align="center">BBRemotes</h1>

<p align="center">
  <b>The Monaco Control System: all your droids, from the remote of your choice.</b><br>
  A free and open-source remote control library for droid builders: one API and one protocol over XBee,
  ESP-NOW, Wi-Fi and Bluetooth LE, with pairing, mixing, telemetry and live parameter tuning built in.
</p>

<p align="center">
  <a href="https://discord.gg/wEAYUV2dQq"><img src="https://img.shields.io/badge/Discord-Join%20the%20community-5865F2?logo=discord&logoColor=white&style=for-the-badge" alt="Join us on Discord"></a>
  &nbsp;
  <img src="https://img.shields.io/badge/Free%20%26%20Open%20Source-yes-2EA44F?style=for-the-badge" alt="Free and Open Source">
</p>

<p align="center">
  Questions, ideas, a droid you want to connect? <b><a href="https://discord.gg/wEAYUV2dQq">Come and talk to us on Discord.</a></b>
</p>

<table>
  <tr>
    <td width="50%" align="center"><img src="doc/images/deck-handheld.jpg" alt="Monaco Deck on a handheld, driving a D-O"></td>
    <td width="50%" align="center"><img src="doc/images/remotes-pair-real.jpg" alt="The Monaco remotes, left and right"></td>
  </tr>
  <tr>
    <td align="center"><b>Monaco Deck</b><br><sub>on a Steam Deck, ROG Ally or PC</sub></td>
    <td align="center"><b>Monaco Remotes</b><br><sub>a concealable hardware pair</sub></td>
  </tr>
</table>

---

## Why BBRemotes?

Every droid builder ends up writing the same remote control code: read a joystick, squeeze it into a radio
packet, parse it on the droid, scale it, and hope that a lost packet doesn't send the droid into a wall. Then the
next droid uses a different radio and it starts all over again, and the remote that drove the last droid can't
drive this one.

BBRemotes separates the parts that every droid shares from the parts that make each droid special:

- **The droid says what it can do.** It declares named *inputs* such as `speed`, `turn` or `dome`. It doesn't
  care which remote, stick or radio feeds them.
- **The remote says what it has.** It declares *axes*: sticks, buttons, pots, its own orientation.
- **The library connects the two.** It handles discovery, pairing, packets, mixing axes into inputs, failsafes,
  telemetry and configuration, over whatever radio the droid has.

The result: any Monaco transmitter drives any Monaco droid. That includes the hardware remotes, a Steam Deck and
a simulator, and you can switch the radio without touching the droid's control code.

## Axes, inputs and mixes

<p align="center">
  <img src="doc/images/mixing.svg" alt="Axes on the transmitter, mixes on the droid, inputs of the droid" width="90%">
</p>

- An **axis** is one control on the transmitter: a stick direction, a knob, a button, the remote's tilt.
  Each axis has a fixed resolution, from 10 bits for a stick down to 1 bit for a button.
- An **input** is one thing the droid can be told to do: drive the left motor, turn the dome, play a sound. In
  code, it is a `float` variable the library keeps up to date, or a callback it calls.
- A **mix** connects them: up to two axes, each shaped by a 5-point curve, added or multiplied into one input.
  Above, the stick's two axes become a differential drive: the left motor gets up plus right, the right motor
  up minus right (the inverted curve in red).

Mixes live **on the droid**. Every transmitter drives it with the same feel, and the remotes and the Deck can
edit the droid's mixes over the air, with a live preview of the curve.

## How it fits together

<p align="center">
  <img src="doc/images/architecture.svg" alt="Transmitters, the Monaco protocol over its radios, and receivers" width="95%">
</p>

## The Monaco Remotes

A pair of small handheld remotes that hide in your hands, so the droid looks like it moves by itself. Each has a
gimbal stick, buttons and an IMU; the left one adds a display with a rotary encoder, the right one two pots. They
run on Seeed XIAO ESP32-S3 boards and speak every Monaco transport.

- **One menu for all your droids:** a stored *setup* per droid (transport, pairing, mixes). Switch between them,
  pair a new droid from the remote, copy or delete setups.
- **Tuning on the go:** edit the droid's mixes and change its parameters right on the remote's display.
- **Satellite mode:** plugged into a PC by USB, a remote becomes the PC's radio, so Monaco Deck can reach droids
  on XBee or ESP-NOW.
- Firmware: [`apps/MonacoRemotes`](apps/MonacoRemotes), menu: [menu structure](apps/MonacoRemotes/doc/menu-structure.md).
- **Building the remotes** from the kit: [soldering and assembly guide](apps/MonacoRemotes/doc/building-the-hardware.md).
- The Monaco Remotes are available for purchase as kits. <a href="https://discord.gg/wEAYUV2dQq">Join our Discord</a> to learn more!

<p align="center">
  <img src="doc/images/remotes-pair-real-hand.jpg" alt="The left Monaco remote in hand" height="400">
  <img src="doc/images/remotes-pair.jpg" alt="CAD render of the Monaco remotes" height="400">
</p>

## Monaco Deck

A full Monaco transmitter for handheld gaming PCs and desktops. It treats the handheld as a remote **pair**: one
half acts as the primary remote and the other as the secondary, gyro included. The droid can't tell the
difference.

- Runs on **Steam Deck and ROG Ally** (Bazzite, SteamOS, Game Mode), Linux, macOS and Windows. One executable, built
  with SDL3 and Dear ImGui.
- Reaches droids over **Wi-Fi, Bluetooth LE, or a satellite transceiver** on USB (a SatBridge board or a Monaco
  remote: ESP-NOW, XBee, ...). It also drives **Droid Depot** and **Sphero** droids (R2-D2, R2-Q5, BB-8, BB-9E) directly.
- Keeps a **setup per droid**, like the remotes: pick a droid from the list and drive.
- Shows a **3D model of your droid**, animated live from the droid's telemetry (URDF models, your own CAD
  meshes welcome).
- **Configures the droid while you drive:** mappings with live curves, typed parameters, a telemetry browser
  with up to 100 Hz streams.

<p align="center">
  <img src="doc/images/deck-mappings.png" alt="Monaco Deck: editing a droid's input mapping" width="70%">
  <br>
  <sub>Editing a droid's mapping: the 5-point curve, with the live stick position in blue.</sub>
</p>

Build and run: [`apps/MonacoDeck`](apps/MonacoDeck).

## Primary and secondary

A pair of remotes, or the two halves of the Deck, are a **primary** and a **secondary** remote. The droid knows
them only by that role, never as left and right. By default the primary drives (speed and turn) and the
secondary does the rest, such as the dome; the droid's mixes decide what each control does. Out of the box the
left remote, or the Deck's left half, is the primary. Left-handers can make the right one primary instead: on
the left remote in Remotes... > Primary, on the Deck in Settings > Mappings. The droid then drives with the
other hand, and nothing on the droid changes.

The buttons are named by role, too: **P1-P8** on the primary, **S1-S8** on the secondary. Buttons 1-4 are the
four function buttons, 5 the stick click, and 6-8 the three on top of a Monaco remote. On the droid they are the
axes Btn1 ... BtnConf of the primary packet and the same plus 19 (`SECONDARY_ADD`) of the secondary one.

## Simulator

<p align="center">
  <img src="doc/images/simulator.png" alt="Monaco Simulator: a simulated D-O on the obstacle course" width="90%">
</p>

A simulated twin of your real droid: a Monaco receiver with the droid's inputs, mixes, parameters and telemetry. Behind it run a 1 ms physics simulation and a replica of the droid's firmware control loop. Drive it from the remotes or the Deck, try mixes and controller gains without risking hardware, or run the obstacle course: slalom, ramps and a seesaw. Droids currently supported by the simulator are D-O, BB-8 and BoxDroid, and more are coming.

It is also the first building block of **sim2real**: driving the simulation and the real droid with the same
inputs, so that the simulation can be fitted to the droid and controllers tuned in simulation.
The Simulator lives in BBDroids, next to the droids it simulates: [BBDroids `Simulator`](https://github.com/bjoerngiesler/BBDroids/tree/main/Simulator) (it builds against this repository; packages there under Actions).

## Features

**The Monaco protocol**
- **Extremely lightweight:** a packet is 18 bytes on the air, header and checksum included, and runs happily
  on small microcontrollers.
- **Low latency:** every control packet carries the complete state of a remote, so there is nothing to
  reassemble or retransmit. A lost packet is simply superseded by the next one.
- **38 live axes per transmitter pair:** 19 per remote (5 × 10 bit, 5 × 8 bit, 1 × 5 bit, 8 × 1 bit), from a
  primary and a secondary remote, or the two sides of a handheld.
- **Designed with safety in mind:** only paired nodes control or configure a droid, and all packets are
  checksummed. A receiver refuses to run without a failsafe. On link loss the library sets the inputs to neutral
  (or a value you choose), and drive inputs only follow the remote again once its stick was centered. What this
  covers and what it doesn't: [doc/Safety.md](doc/Safety.md).
- **Security by password:** pairing needs the droid's password (it never goes over the air), and ESP-NOW
  traffic between paired nodes is encrypted; XBee encryption is planned. Meant for droids at
  home and at conventions, not a hardened system: see [doc/Security.md](doc/Security.md).
- One protocol over **XBee**, **ESP-NOW**, **UDP** (Wi-Fi, LAN and loopback), **Bluetooth LE**, and
  **Satellite**: through a USB radio bridge, which is a SatBridge board or a Monaco remote in bridge mode.

**Control**
- Discovery and pairing, from the remote or the Deck
- Up to two axes mixed into each input with **5-point curves**, added or multiplied
- Inputs as `float` references that update silently, or as callbacks called with each new value
- **Actions** for the droid's other functions (doors, arms, sounds, routines), in named groups the remotes list
  by themselves. Monaco Remotes fire them from a menu or put them on buttons; Monaco Deck shows them as buttons on its screen. Only
  the active remote can fire them, and holds stop on link loss and E-stop. They come in the following variants:
  - **triggers** fire once (e.g. play a sound),
  - **toggles** switch on and off with the droid keeping the state (e.g. opening a door), and
  - **holds** run while the button is held (e.g. extend an arm).
- Pairing, mixes and parameters **persist** on every node (ESP32 NVS, files on hosts)
- Commercial droids over Bluetooth LE: **Droid Depot** and **Sphero** (R2-D2, R2-Q5, BB-8, BB-9E), mixed on the transmitter

**Configuration and telemetry**
- **Remote parameters**: droids publish typed parameter groups (bounded numbers, booleans, text, secrets,
  read-only values). Remotes and the Deck read and change them, and save them on the droid.
- **Base telemetry**: speed, attitude and battery, sent back to the remote
- **Extended telemetry**: droids describe their channels (group, name, unit, scale), and a configurator
  subscribes to a stream at up to 100 Hz
- **Model query**: the droid names its type and URDF model, so tools can show and animate the right droid

**Platforms**
- **ESP32** (Arduino core 3; S3, C3 and classic with Bluetooth LE through NimBLE; the S2, which has no
  Bluetooth, needs `lib_ignore = NimBLE-Arduino` in its `platformio.ini`)
- **SAMD**: the Arduino MKR WiFi 1010 (XBee); **mbed Nano** boards (Nano 33 BLE, Nano RP2040 Connect): the
  library compiles (XBee), but hasn't run on one yet
- Not AVR (Uno, Mega, LilyPad): no C++ standard library there, and too little RAM
- **macOS, Linux and Windows** (Windows: built with MinGW-w64, as MSVC can't lay out the packets; no Bluetooth LE
  there yet)

**Tools**
- [`examples/MouseDroid`](examples/MouseDroid): a complete small droid as a sketch for the Arduino IDE: steering, drive,
  actions, parameters and E-stop over ESP-NOW
- [`apps/MonacoHostTools`](apps/MonacoHostTools): command-line receiver, transmitter and a bridge to
  the browser simulation and remote viewer
- [`examples/MCSReceiver`](examples/MCSReceiver), [`examples/MCSTransmitter`](examples/MCSTransmitter):
  minimal Arduino starting points (ESP32, ESP-NOW); [`examples/XBeeReceiver`](examples/XBeeReceiver): the
  receiver over XBee, for boards without ESP-NOW (MKR WiFi 1010)
- [`apps/SatBridge`](apps/SatBridge): firmware for an ESP32 board as a USB radio bridge
- [`apps/SimBridge`](apps/SimBridge): firmware for an ESP32 board as a receiver for the browser simulations,
  on USB serial (`monaco_simbridge` does the same without a board)
- [`apps/models`](apps/models): URDF droid models (D-O, BB-8, R2-D2, MSE-6, BoxDroid) with telemetry bindings

## A minimal droid

```cpp
#include <LibBBRemotes.h>
using namespace bb::rmt;

MESPProtocol protocol;              // Monaco over ESP-NOW; XBee, UDP or BLE work the same way
float speed = 0, turn = 0;          // the droid's inputs: the library keeps them up to date

void setup() {
  protocol.init("MyDroid");                               // the name remotes see when they search
  Receiver* rx = protocol.createReceiver();
  rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);      // default mapping; remotes can change it
  rx->addInput(INPUT_NAME_TURN_RATE, turn, AXIS_JOY_H);
  useNVSStorage(protocol);                                // keep pairing, mixes and parameters
  protocol.restore();
  protocol.setCommTimeoutWatchdog(0.25, [](Protocol*, float) { /* stop */ });  // required
}

void loop() {
  protocol.step();                                        // drive with speed and turn
}
```

Pair it from a Monaco remote or from Monaco Deck, and drive. The full example is in
[`examples/MCSReceiver`](examples/MCSReceiver); for the Arduino IDE, start with
[`examples/MouseDroid`](examples/MouseDroid).

Parameters that a remote can read and tune. Add them before `protocol.restore()`, which loads the saved values;
they are saved on the droid when the remote asks for it:

```cpp
float maxSpeed = 1.0;
protocol.parameters().group("Drive").add("maxSpeed", maxSpeed).range(0, 2).help("Speed at full stick, m/s");
```

Actions: the droid's other functions (doors, arms, routines), which remotes list and fire from a menu or their buttons (Monaco
Remotes) or from buttons on the screen (Monaco Deck):

```cpp
ActionRegistry& actions = rx->actions();
actions.group("Doors").addToggle("Utility", [](bool open) { utilityArm.set(open); });
actions.group("Arms").addHold("Extend", [](bool on) { armMotor.run(on); });
actions.group("Arms").addTrigger("Wave", []() { startWave(); });
```

The comm timeout watchdog is required: a receiver without one refuses to operate. When it fires, the library
has already set `speed` and `turn` to 0, and they stay there until the remote's stick was centered; the callback
brings the droid to a controlled stop (see [doc/Safety.md](doc/Safety.md)). Choose the timeout as a
trade-off between stopping distance and false alarms. At 25 control packets per second, 0.25 s is about 6 lost
packets in a row; a 100 kg R2 at 1.5 m/s still covers 38 cm before it starts braking (75 cm at 0.5 s). Shorter
timeouts stop sooner, but on a busy 2.4 GHz band (conventions) a short burst of interference can then stop the
droid for no reason. Heavy or fast droids should stay at 0.25 s or below; a small droid on a crowded floor can
afford more.

## Repository

| Path | What |
|---|---|
| [`src`](src) | The library (PlatformIO / Arduino: [`LibBBRemotes.h`](src/LibBBRemotes.h)) |
| [`host`](host) | Arduino compatibility layer for macOS, Linux and Windows, and the BLE backends for macOS and Linux |
| [`apps/MonacoRemotes`](apps/MonacoRemotes) | Firmware of the Monaco remotes |
| [`apps/MonacoDeck`](apps/MonacoDeck) | Monaco Deck, the handheld and PC transmitter |
| [`apps/MonacoHostTools`](apps/MonacoHostTools) | Command-line receiver, transmitter and simulation bridge for PCs |
| [`apps/SatBridge`](apps/SatBridge), [`apps/SimBridge`](apps/SimBridge) | ESP32 firmware: radio bridge for PCs, receiver for the browser simulations |
| [`apps/models`](apps/models) | Droid models (URDF) |
| [`examples`](examples) | Starting points: minimal receivers and a transmitter (ESP-NOW, XBee), MouseDroid (a complete droid for the Arduino IDE), a Monaco Deck plugin |
| [`doc`](doc) | Background: the [Monaco Control System presentation](doc/20251201%20Monaco%20Control%20System.pdf), protocol notes, testing guide |

## Free and Open Source

BBRemotes is **Free and Open Source Software**, released under the [Apache License 2.0](LICENSE). The library,
the remote firmware, Monaco Deck and the simulator are all here: use them, study them, change them, and build your
own remotes and droids on them, also in your own products, open or closed. The one thing we ask in return, and
the license requires: keep the attribution in the [NOTICE](NOTICE) file with what you pass on. Improvements and
new droids are very welcome as pull requests, under the same license: see
[CONTRIBUTING.md](CONTRIBUTING.md).

## Community and status

BBRemotes is a hobby project of the Bavarian R2 Builders and under active development. Droids running with it
today: **R2-D2, BB-8, D-O and MSE-6**, plus the simulator.

| Part | Status |
|------|--------|
| Library API (protocol, transmitter, receiver, mixes, parameters, telemetry) | Stable |
| Monaco protocol over ESP-NOW, XBee and UDP | Stable |
| Satellite (SatBridge, remote in bridge mode) | Stable |
| Monaco Remotes firmware, Monaco Deck | Stable |
| Monaco protocol over Bluetooth LE | Experimental |
| Sphero and Droid Depot | Experimental: reverse-engineered, a vendor firmware update can break them |
| Simulator | Experimental |
| Windows | Stable |

Stable parts change only with a new major version; experimental parts can change in any release.

**Compatibility.** The Monaco wire format has its own protocol version, carried in discovery and pairing. It
changes only when the packets change incompatibly. Nodes with different protocol versions don't pair, and the
remotes and Monaco Deck say which side needs a firmware update, instead of failing silently -- also when one
side of an existing pairing gets new firmware. Deck and the remotes also show each droid's library and
firmware version (set yours with `setFirmwareVersion()`). BBRemotes 1.0 is
protocol version 1; firmware from before 1.0 is version 0 and doesn't pair with 1.0 nodes. Within a protocol
version, new features use the free bits in the packets, and older nodes ignore them. The wire format is
specified byte by byte in [doc/Protocol.md](doc/Protocol.md), for anyone who wants to write their own client.

Questions, bug reports, or a droid of your own to connect? Join us on
**[Discord](https://discord.gg/wEAYUV2dQq)**.

---

<sub>Star Wars, R2-D2, BB-8, D-O and MSE-6 are trademarks of Lucasfilm Ltd. BBRemotes is a fan
project of droid builders, not affiliated with or endorsed by Lucasfilm Ltd. or The Walt Disney Company. Steam
Deck, ROG Ally, Droid Depot and Sphero are trademarks of their respective owners; the handheld in the picture is
an illustration, not a product photo.</sub>
