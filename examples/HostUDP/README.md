# HostUDP: Monaco over UDP on a PC

Two small programs that run BBRemotes on macOS or Linux, without Arduino and without hardware:

- `udp_rx`: a receiver that behaves like a small droid. It has the inputs `turn` and `vel` (default mixes from axes 0 and 1), accepts pairing, prints what it receives, and sends telemetry back at 10 Hz.
- `udp_tx`: a transmitter. It discovers receivers, pairs with one, sends a sine on axis 1 and a cosine on axis 0 at 25 Hz, and prints the telemetry it gets back.

They use the real protocol code (discovery, pairing, control, telemetry, mixes) over the `MUDPProtocol` transport, so they are useful for trying out protocol changes and for testing without remotes or droids.

- `udp_simbridge`: SimBridge without the ESP32. A receiver named "SimBridge" with D-O's inputs and default mixes (like `examples/SimBridge`) that serves the browser simulations (D-O, BB-8: button "Network remote") over a WebSocket on `ws://localhost:7702`, with the same text lines as SimBridge's USB serial: `AX L JoyH=... JoyV=...` (the raw axes of each packet, labelled with NewRemote's axis names, for working on mappings) and `BBR turn=... vel=...` (all inputs after mixing) to the simulation, `TEL speed=... heading=...` back to the remote. Formats and the input/mix table are in `../SimBridge/src/SimBridgeCore.h`, shared with the ESP32 SimBridge. Any WebSocket client can connect, e.g. an automation script. It uses the LAN interface by default (the remote is a real device); `BBR_UDP_IF=<ip>` picks one.

## Build and run

```
make                 # builds udp_rx and udp_tx (library sources from ../../src, Arduino API from ../../host)
make check           # runs a receiver and a transmitter against each other for a few seconds
make SAN=1           # with AddressSanitizer and UBSan (run "make clean" when switching)
```

By hand, in two terminals:

```
./udp_rx MyDroid          # [name] [seconds]
./udp_tx MyDroid          # [receiver name] [seconds]; without a name it pairs with the first receiver found
```

Any number of receivers and transmitters can run at the same time; a transmitter only talks to the receiver it paired with.

## Network

Each node has its own unicast socket (address shown as `ip:port`, e.g. `127.0.0.1:52701`). Broadcast packets (discovery, come-alive) go to the multicast group `239.255.66.82:7701`, with multicast loopback on, so all nodes on the same computer see each other.

The examples use the loopback interface by default: that works without a network and without the macOS "Local Network" permission. To reach an ESP32 running `MUDPProtocol` on the same WiFi, set `BBR_UDP_LAN=1` to use the LAN interface (the one the multicast route goes through), or `BBR_UDP_IF=<the Mac's IP>` to pick the interface explicitly, e.g. when the Mac is on the remote's access point and also on Ethernet. On macOS the terminal app then needs the Local Network permission (System Settings → Privacy & Security → Local Network); without it, sending fails with "No route to host".

## Host build of the library

`../../host/` contains a minimal Arduino API (`Arduino.h`: `String`, `Serial`, `millis()`, `delay()` on the system clock) that is enough to compile the whole library. With `BBR_HOST` defined (the header does that), `BBR_HAS_UDP` is on and ESP-NOW and BLE are off. To use it in your own program, compile all of `../../src/**/*.cpp` and `../../host/arduino_host.cpp` with `-I../../host/include -I../../src`, as the Makefile does.
