# XBeeReceiver

The [MCSReceiver](../MCSReceiver/) example over XBee instead of ESP-NOW, for boards that have no ESP-NOW: set up for the Arduino MKR WiFi 1010 (SAMD), with an XBee on `Serial1`. It works the same way on an ESP32 with an XBee.

## Running it

1. Put your droid password on the first line of `bbr_password.txt` next to `platformio.ini`. The build stops without it (see [doc/Security.md](../../doc/Security.md)). Keep the file out of version control.
2. Connect the XBee to `Serial1` (on the MKR boards: pins 13 RX and 14 TX). On `init()` the library finds the XBee's baud rate and sets it up (channel, PAN). A new XBee is set up once through "+++" (5 to 25 s at the first start); after that it starts in API mode right away.
3. `pio run -t upload`, then `pio device monitor`.
4. Pair a Monaco Remote (XBee) with "Receiver", or Monaco Deck through a remote as the satellite transceiver, and move the stick.

## Differences from the ESP-NOW example

- **No stored pairing.** `useNVSStorage()` is ESP32-only. On SAMD, pass your own load and save functions to `Protocol::setStorageFunctions()` (e.g. on top of the FlashStorage library, see `BBRSelfStorage.h`), or pair again after each restart.
- **Not encrypted.** XBee links pair with the password, but their traffic isn't encrypted yet (see [doc/Security.md](../../doc/Security.md)).
- **No `Serial.printf()`** on SAMD: the example prints with `print()`.

The notes for a real droid in the [MCSReceiver README](../MCSReceiver/README.md#for-a-real-droid) apply here too.
