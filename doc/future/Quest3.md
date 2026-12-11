# Future: telepresence with a Quest 3

Status: future, not planned (2026-12-11). Nothing implemented.

## Goal

Drive a droid from a Meta Quest 3 and see through its camera. The droid's head follows the user's head, so
looking around in the headset looks around through the droid.

## What already works

The video side has been tried: an FPV camera on the droid, its receiver on a USB-C dongle that shows up on the
Quest as a webcam (UVC). Digital FPV is very fast and looks good; analog is probably even faster but the picture
is poor. Both show up on the Quest the same way, so the app doesn't care which one is used.

What's missing is the control side: head pose and controllers to the droid, telemetry back.

## Architecture

```
            Quest 3
  ┌──────────────────────────┐
  │ app (Godot 4 + OpenXR)    │
  │  ├ video:  UVC webcam     │◄── USB-C hub ◄── FPV receiver dongle ◄~~ FPV camera on the droid
  │  ├ BBRemotes (C++, NDK)   │
  │  │   MSatProtocol         │◄─► USB-C hub ◄─► SatBridge (ESP32, ESP-NOW) ◄~~► droid
  │  └ HUD: telemetry         │
  └──────────────────────────┘
```

### Droid link: SatBridge over USB, not Wi-Fi

UDP over Wi-Fi works at home but not at conventions, where the 2.4 GHz band is full and there is no network you
control. Use the same solution as Monaco Deck: a SatBridge ([`apps/SatBridge`](../../apps/SatBridge/), e.g. a
Seeed XIAO ESP32-S3, or a Monaco remote in bridge mode) on USB, running ESP-NOW. Same range as the Monaco remotes,
no network needed, and it reaches every ESP-NOW droid. Video dongle and SatBridge go on a small 2-port USB-C hub.

On the software side, `MSatProtocol::init(nodeName, Stream*)` already takes any serial stream. On Android there is
no `/dev/tty*` for USB devices: the app gets the device from `UsbManager` (with a permission prompt), and the
serial link is USB CDC-ACM. Either:

- open the device in Java/Kotlin with [usb-serial-for-android](https://github.com/mik3y/usb-serial-for-android)
  (MIT) and pass bytes to C++ over JNI, or
- pass the file descriptor from `UsbManager` to C++ and talk CDC-ACM with libusb (LGPL, dynamically linked).

Either way, wrap it in a `Stream` and hand that to `MSatProtocol`. Everything above it (pairing, mixes,
parameters, telemetry) is unchanged. UDP can stay as a second option for home use.

### Inputs

The Quest is an ordinary Monaco transmitter. Inputs:

- head yaw, pitch, roll (relative to a recentered "forward")
- both controllers: sticks, triggers, grip, buttons

The droid's receiver-side mixes map them as with any other transmitter; no droid firmware changes. Sending rate
25–50 Hz, like the Deck. Head angles are absolute, so a lost packet costs nothing.

Things to decide per droid in the mixes:

- **Head range.** The head has mechanical limits; beyond them the picture just stops turning. Optionally, yaw
  beyond the head's range could turn the body (e.g. D-O), so the user can keep turning.
- **Recentering.** The Quest's recenter (holding the Meta button) must also reset the droid's head to centre and
  never make it jump.

### Latency and comfort

The video is head-locked to the droid, not to the user, so it lags the user's head motion by the video plus
control latency. That is what makes telepresence uncomfortable. Mitigation: show the video as a large panel in
world space, placed where the droid's head was pointing when the frame was taken, not glued to the user's view.
Then the user's head moves freely and the picture catches up with them.

FPV video carries no metadata, so the frame's head angle comes from timing: measure the end-to-end latency once
per setup (e.g. a fast head turn, watching where the picture settles) and use the head angle from that many
milliseconds earlier. The latency of an FPV link is nearly constant, so one number should do. The droid's reported
head angles (telemetry) are better than the commanded ones, if the droid sends them.

### HUD

Telemetry as a panel in the user's view (battery, drive mode, link quality, comm timeout), not pinned to the droid:
the user needs it whether or not they can see the droid.

### Safety

- **Dead man's switch:** drive only while a grip button is held; released means neutral.
- **Headset off means stop:** the proximity sensor tells when the headset comes off; send neutral.
- **Link loss:** the droid's comm-timeout watchdog handles it, as with the remotes.
- **Video loss:** stop driving when no frames arrive for a while; the user is blind then.

### Power

The FPV receiver and the ESP32 run off the Quest's USB-C port, draining its battery. A hub with power-delivery
pass-through lets a battery pack power everything (and charge the Quest).

## Engine

Godot 4: MIT license, OpenXR with Quest support, C++ through GDExtension. LibBBRemotes builds for the host already
(no Arduino); building it for Android arm64 with the NDK should be straightforward. Parts of Monaco Deck (`Link`,
`Setups`, `UrdfModel`) could be reused.

Unity is proprietary and awkward with Apache-2.0 C++; native OpenXR means writing a lot of rendering yourself.

The app is sideloaded (developer mode), not published in the store.

## Things to try first on hardware

1. Read the FPV dongle as a webcam in Godot (or a minimal Android app) and measure latency.
2. A SatBridge and the dongle on one hub: both enumerate, permissions, power.
3. Serial to the SatBridge from the Quest: pair with a droid, send head yaw to D-O's head.

## Not planned: mixed reality

Pinning telemetry to the tracked droid in passthrough would look great but isn't worth the work: the telemetry is
needed whether or not the droid is in view.

One idea to keep: a **convention game** where a real droid runs through a virtual obstacle course. That needs the
droid's position in the room. Options, cheapest first:

- align once by hand, then follow the droid's odometry telemetry (drifts; re-align with a button)
- a Quest controller strapped to the droid (tracked by the headset while in view)
- AprilTag/ArUco markers through the Passthrough Camera API
- a small detector (trained on renders of the CAD models plus photos) finding the droid in the camera image,
  plus the Quest's Depth API for the distance; avoid AGPL detectors (Ultralytics YOLO), use Apache-licensed ones
  (NanoDet, YOLOX, MediaPipe/TFLite)
