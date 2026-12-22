# MCSTransmitter

A remote control with one joystick in about 40 lines: a Monaco transmitter over ESP-NOW. It pairs with the first receiver it finds, for example the [MCSReceiver](../MCSReceiver/) example, and sends the stick's two axes to it.

This is a deliberately minimal example. It shows how little code a BBRemotes transmitter needs, not how to build a remote. Read the notes below before you use it to drive anything that moves.

## Running it

1. Put the droid's password on the first line of `bbr_password.txt` next to `platformio.ini`. The build stops without it (see [doc/Security.md](../../doc/Security.md)). The file is in `.gitignore`: keep it out of version control.
2. Connect a 2-axis analog joystick to A1 (horizontal) and A2 (vertical), or change the pins at the top of the file. `platformio.ini` is set up for a Seeed XIAO ESP32-S3.
3. Switch on the receiver, then `pio run -t upload` and `pio device monitor`. The transmitter keeps looking for receivers until it has paired with one.

## For a real remote

- **Calibrate the stick.** The example sends `analogRead()` straight through, assuming the stick rests at exactly half the range. Cheap joysticks rarely do, so the droid creeps. Measure the center at startup (with the stick untouched) or store a calibration, send the axes as -1..1 around that center with `UNIT_UNITY_CENTERED`, and add a small deadband.
- **Check the ADC range.** The ESP32 reads 0..4095 (12 bits). Many other Arduino boards read 0..1023 by default: change the divisor, or set `analogReadResolution(12)` where the board supports it.
- **Check the directions.** Receivers expect right and forward to be positive. Depending on how your stick is mounted, invert an axis (`1.0f - value` in `UNIT_UNITY`).
- **Pair with the right droid.** The example pairs with the first receiver it discovers. With several droids switched on, that may be the wrong one: pick by name (`discoveredNode(i).name`) or let the user choose.
- **Keep the pairing.** The example pairs anew on every start. To remember the receiver, call `useNVSStorage(protocol)` and `protocol.restore()` after `init()`, and pair only if `isPaired()` is still false.
- **Add an E-stop.** Wire a button and call `tx->setEstop(digitalRead(ESTOP_PIN) == LOW)` in `loop()`. The droid latches the E-stop until it is cleared on the droid, or from a remote if the droid allows that (`setRemoteEstopReset`).
- **Keep the heartbeat in your control loop.** Call `tx->heartbeat()` where you read the inputs, not from a timer or radio code: it tells the droid that your loop is alive, and the droid stops if it hangs while the radio keeps sending.
- **Other transports.** Replace `MESPProtocol` with `MXBProtocol` (XBee), `MUDPProtocol` (Wi-Fi) or `MBLEProtocol` (Bluetooth LE), or choose at runtime with `ProtocolFactory::getOrCreateProtocol(type)`. XBee uses `Serial1` at its default pins. If your XBee is connected to other pins, call `Serial1.setPins(rx, tx)` before `protocol.init()`, e.g. `Serial1.setPins(D7, D6)` on a XIAO. The commercial protocols (Sphero, DroidDepot) also need `protocol.connect()` after pairing.
- **Name your axes.** `tx->setAxisName(AXIS_JOY_H, "JoyHor")` lets configurators such as Monaco Deck show meaningful names when they edit the droid's mixes.
