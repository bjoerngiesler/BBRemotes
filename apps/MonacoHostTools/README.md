# MonacoHostTools: Monaco on a PC

Small programs that run BBRemotes on macOS, Linux or Windows, without Arduino. They use the real protocol code (discovery, pairing, control, telemetry, mixes, parameters), so they are useful for trying out protocol changes, for testing remotes without a droid, and for driving simulations.

- `monaco_rx`: a receiver that behaves like a small droid. It has the inputs `turn` and `vel` (default mixes from axes 0 and 1), accepts pairing, prints what it receives, and sends telemetry back at 10 Hz (with `--battery <volts>[,low|critical]` also a battery, e.g. for Monaco Deck's battery display). Example parameters of every type for configurators (see the comment at the top of [`monaco_rx.cpp`](monaco_rx.cpp)).
- `monaco_tx`: a transmitter. It discovers receivers, pairs with one, sends a sine on axis 1 and a cosine on axis 0 at 25 Hz, and prints the telemetry it gets back.
- `monaco_simbridge`: SimBridge without the ESP32. A receiver named "SimBridge" with D-O's inputs and default mixes (like [`apps/SimBridge`](../SimBridge/)) that serves the browser simulations (D-O, BB-8: button "Network remote") and the remote viewer over a WebSocket on `ws://localhost:7702`, with the same text lines as SimBridge's USB serial: `AX L JoyH=... JoyV=...` (the raw axes of each packet, labelled with Monaco Remotes' axis names, for working on mappings) and `BBR turn=... vel=...` (all inputs after mixing) to the simulation, `TEL speed=... heading=...` back to the remote. It also sends `NODE paired "<name>" <address>` when a remote pairs and `LOG <text>` with a SatBridge's log lines. Formats and the input/mix table are in [`../SimBridge/src/SimBridgeCore.h`](../SimBridge/src/SimBridgeCore.h), shared with the ESP32 SimBridge. Any WebSocket client can connect, e.g. an automation script.
- [`viewer.html`](viewer.html): the remote viewer. Open it in any browser while `monaco_simbridge` runs; it connects to `ws://localhost:7702` (or `?ws=ws://host:port`) and shows each remote (left = primary, right = secondary) live: joystick, roll/pitch and heading, accelerometer, pots, battery, buttons and packet rate, plus all receiver inputs after mixing and an event log.

## Transports

All three programs take the same options ([`Transport.h`](Transport.h)):

| Option | Transport |
|---|---|
| `--udp` (default) | Monaco over UDP. `--loopback` (this computer only), `--lan` (the LAN interface), `--if <ip>` (that interface), `--port <n>` (local port; default 7710 or the next free one) |
| `--sat <device>` | Through a SatBridge (`../SatBridge`, e.g. a XIAO on USB) on that serial port: reaches ESP-NOW remotes and droids. Peers see the bridge's address. The bridge's log lines show up as `[bridge] ...`. If the bridge is a Monaco remote: `--sat-bridge espnow\|xbee\|ble\|udp` (and `--sat-channel <n>`) switches it into bridge mode with that radio |
| `--ble` | Monaco over Bluetooth LE: CoreBluetooth on macOS, BlueZ on Linux. The program keeps its node ID -- the address remotes pair with -- in `ble_id_<name>.bin` |

`monaco_rx` and `monaco_tx` use the loopback interface by default (no network, no macOS permission needed); `monaco_simbridge` uses the LAN, because the remote is a real device. Pairing and mixes are kept per transport in `<program>_<name>_<transport>_state.bin`, so a receiver restarted with the same transport still knows its transmitters.

```
./monaco_simbridge                              # remotes on Wi-Fi (UDP)
./monaco_simbridge --sat /dev/cu.usbmodem2101   # remotes on ESP-NOW, through a SatBridge
./monaco_simbridge --ble                        # remotes on Bluetooth LE
```

**Bluetooth LE on macOS:** the first run asks for the Bluetooth permission for the terminal app (System Settings → Privacy & Security → Bluetooth). Remotes see at most 8 characters of the name ("SimBridge" shows up as "SimBridg"): a longer name doesn't fit into the advertisement next to the node ID, and macOS would then hide the ID where only Apple devices can read it. A remote paired with a tool reconnects by itself when the tool starts again.

**Bluetooth LE on Linux:** needs bluetoothd (BlueZ) and libsystemd's development files to build (`dnf install systemd-devel`, `apt install libsystemd-dev`; without them the tools build without BLE). `BBR_BLE_ADAPTER=hci1` picks another adapter. Only one BLE program at a time per computer (each registers the Monaco service with BlueZ). Names are cut to 8 characters, as on macOS. In a distrobox, the container must reach the host's system D-Bus: check with `busctl tree org.bluez`.

## Build and run

```
make                 # builds all programs (library sources from ../../src, Arduino API from ../../host)
make check           # an intruder is ignored; receiver and transmitter for a few seconds; pairing and a changed mix survive a restart
make SAN=1           # with AddressSanitizer and UBSan (run "make clean" when switching)
```

By hand, in two terminals:

```
./monaco_rx MyDroid          # [name] [seconds]
./monaco_tx MyDroid          # [receiver name] [seconds]; without a name it pairs with the first receiver found
```

Any number of receivers and transmitters can run at the same time; a transmitter only talks to the receiver it paired with.

## UDP network details

Each node has its own unicast socket (address shown as `ip:port`, e.g. `127.0.0.1:7711`). Broadcast packets (discovery, come-alive) go to the multicast group `239.255.66.82:7701`, with multicast loopback on, so all nodes on the same computer see each other.

To reach an ESP32 running `MUDPProtocol` on the same Wi-Fi, use `--lan` (the interface the multicast route goes through), or `--if <the computer's IP>`, e.g. when it is on the remote's access point and also on Ethernet. On macOS the terminal app then needs the Local Network permission (System Settings → Privacy & Security → Local Network); without it, sending fails with "No route to host". The environment variables of the earlier HostUDP tools still work: `BBR_UDP_LAN=1`, `BBR_UDP_IF=<ip>`, `BBR_UDP_PORT=<n>`.

## Host build of the library

[`../../host/`](../../host/) contains a minimal Arduino API ([`Arduino.h`](../../host/include/Arduino.h): `String`, `Serial`, `millis()`, `delay()` on the system clock, `HardwareSerial::openDevice()` for serial ports) that is enough to compile the whole library. With `BBR_HOST` defined (the header does that), `BBR_HAS_UDP` is on and ESP-NOW is off. To use it in your own program, compile all of `../../src/**/*.cpp` and [`../../host/arduino_host.cpp`](../../host/arduino_host.cpp) with `-I../../host/include -I../../src`, as the Makefile does.
