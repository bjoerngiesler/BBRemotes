# Which receiver / transmitter combination do we want?

**Historical planning note (2025).** Much of this has been built since (Monaco over ESP-NOW, XBee, BLE and UDP,
Monaco Deck, Sphero support, the MouseDroid example); see the [README](../README.md) for the current state.

Grand plan: 
* We want to be able to drive any droid from one of three transmitter sources:
    * Monaco remotes (pair of handheld concealable remotes)
    * PC controller application on Mac/Linux/Windows, with Steam Deck / ROG Ally / similar the explicit goal
    * PC sim2real automation on Mac/Linux/Windows
* Droids should be free to implement communication protocol, as they are the ones giving range, update rate, and microcontroller capabilities.
* We want to be able to optionally visualize the output from the remotes on a PC screen, inspect the network structure, etc.

## Protocols
The Monaco part of BBRemotes is supposed to implement the following transport protocols:
* XBee (implemented, tested)
* ESPnow (implemented, tested)
* UDP (implemented, tested)
* Serial Satellite (implemented, partially tested)
* BluetoothLE (not implemented yet)
* WebSockets translator (partially implemented, only receiver side)

The non-Monaco part we support is more sketchy:
* BLE Droid Depot (implemented, partially tested)
* BLE Sphero (implemented, currently broken, needs review, priority 2)

## Transmitters
We want to implement the following transmitters:
* Monaco Remotes (pair of handheld concealable remotes, implemented, tested)
    * Directly support XBee, ESPnow, UDP, BLE
    * Can be used as a Satellite dongle for the PC-based transmitter
* PC-based transmitter with mouse or joypad input, runnable on ROG Ally, Steam Deck, or regular Mac/Win/Linux PC with a connected joypad (not implemented)
    * Directly supports UDP, BLE
    * Can use a Satellite dongle (either a Monaco Remote providing ESPnow or XBee, or just a naked ESP32-S3 providing USBnow.)
* Sim-based transmitter for sim2real matching (not implemented)
* Example Arduino and host transmitters

## Receivers

### Droids
* D-O (implemented, not thoroughly tested with new framework)
* BB-8 (partially implemented, not tested)
* Mouse (implemented, not thoroughly tested with new framework)
* Ballbot (not implemented)
* Legbot (not implemented)
* Balancing R-2 (not implemented)

### Other
* PC-based receiver to visualize inputs (partially implemented but only in sim)
* Example Arduino and host receivers

## Derived requirements:
* We are doing good on the protocol front, at least as far as hardware is concerned.
* For the PC applications, some plumbing is required. For the transports a droid or physical remote might use:
    * UDP: AFAIK you can't directly access local network from the browser, so the WebSocket server must be able to speak the full protocol. I don't think it does yet.
    * Bluetooth LE: Not sure if browsers can access this directly, can they? I think I've seen browser applications communicate to BLE hardware directly.
    * XBee / ESPnow: This can be handled by one of the remotes set to a Satellite protocol I think, if the Satellite protocol can be really transparent to both sides; in which case the WebSocket server talks to the USB serial port on the remote.
    * ...which sounds to me like we need to 
        * crank open the WebSocket server to support the full protocol, in both directions, including parameter / axis / mix configuration
        * write a PC-based receiver / visualizer that could be factored out of the sim, but needs to visualize more raw data, gyro, accel, ..., and talks to the WebSocket server
        * write a PC-based transmitter that talks to the WebSocket server
        * write a sim2real component that runs a droid simulation and the corresponding real droid at the same time.
