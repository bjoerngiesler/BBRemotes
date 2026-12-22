# MCSReceiver

The droid side of a remote control in about 40 lines: a Monaco receiver over ESP-NOW with two inputs, speed and turn rate, which it prints on the serial console for every packet it receives. Pair it with the [MCSTransmitter](../MCSTransmitter/) example, a Monaco Remote or Monaco Deck.

This is a deliberately minimal example. It shows how little code a BBRemotes receiver needs, not how to build a droid. Read the notes below before you put it into anything that moves.

## Running it

1. Put your droid password on the first line of `bbr_password.txt` next to `platformio.ini`. The build stops without it. Remotes and Monaco Deck pair using the same password (see [doc/Security.md](../../doc/Security.md)). The file is in `.gitignore`: keep it out of version control.
2. `platformio.ini` is set up for a Seeed XIAO ESP32-C3. For another ESP32 board, change `board`.
3. `pio run -t upload`, then `pio device monitor`.
4. Pair a transmitter with "Receiver" and move the stick.

## For a real droid

- **Stop properly in `timeoutCB()`.** When the link drops, the library sets speed and turn to 0 and calls the timeout callback once. Bring the droid to a controlled stop there: brake with a limited ramp, or for a balancing droid keep balancing with a zero setpoint. "Motors off" is not always the safe choice. See [doc/Safety.md](../../doc/Safety.md).
- **Choose the timeout.** 0.25 s is about 6 lost packets at 25 Hz. A shorter timeout stops sooner; a longer one rides out interference on a busy 2.4 GHz band, at a convention for example. The [main README](../../README.md#a-minimal-droid) discusses the trade-off.
- **Inputs stay at neutral until the stick is centered.** After a timeout or at pairing, the library holds speed and turn at 0 until the remote's stick has been centered. Don't work around it: it keeps a droid from jumping off when a remote reconnects with the stick deflected.
- **Handle the E-stop.** A remote's E-stop button is latched by the receiver. Use `rx->setEstopCallback()` to stop the droid. Clear it in your code with `rx->resetEstop()`, or let the remotes clear it ("Clear E-Stop" in the remote's droid menu) with `rx->setRemoteEstopReset(true)`, if your droid is safe when it starts again.
- **Don't print every packet.** Printing at 25 Hz or more costs time in a control loop. Print less often, or only when something changed.
- **Don't block in `loop()`.** `protocol.step()` must run often. Long `delay()`s or blocking motor code delay packets and can make the watchdog fire.
- **Serial without a computer.** Some boards, those with native USB among them, lose the first lines printed before the serial monitor connects. That's harmless here. Don't add `while(!Serial);`: a droid without a computer attached would wait there forever.
- **Other transports.** Replace `MESPProtocol` with `MXBProtocol` (XBee), `MUDPProtocol` (Wi-Fi) or `MBLEProtocol` (Bluetooth LE). XBee uses `Serial1` at its default pins. If your XBee is connected to other pins, call `Serial1.setPins(rx, tx)` before `protocol.init()`. Check `createReceiver()` for `nullptr` if your code may use a protocol that can't receive.
- **More inputs.** Add one `addInput()` per input your droid has. Each one gets a default mix from a remote axis; remotes can change the mixes, and `useNVSStorage()` keeps those changes across restarts.
