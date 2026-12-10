# SatBridge

Firmware for a small ESP32 board that brings ESP-NOW to a device that doesn't have it. The bridge forwards
Monaco packets between ESP-NOW and a serial line (USB or UART), with their addresses, in both directions.
Everything else -- pairing, mixes, parameters, telemetry -- is done by the device at the other end of the serial
line, which runs `MSatProtocol` ([src/MCS/Sat/](../../src/MCS/Sat/)). Remotes and droids see the bridge's radio
address as the address of that device.

The bridge itself is not a node: it doesn't show up in a search, doesn't pair and stores nothing. It needs no
password; the device behind it pairs and hands the bridge the link keys, so ESP-NOW traffic stays encrypted.

## What it's for

- **Monaco Deck on a handheld or PC** ([apps/MonacoDeck](../MonacoDeck/README.md)): plugged into USB, the bridge
  gives the Deck the range of the Monaco remotes and reaches every ESP-NOW droid, without Wi-Fi. In the Deck:
  Droids, New droid..., Satellite transceiver..., the bridge's port, protocol "SatBridge board".
- **A droid without ESP-NOW**, e.g. an Arduino MKR WiFi 1010: the bridge on the droid's UART makes it an
  ESP-NOW droid.
- **Tests:** two bridges stand in for a remote and a droid on a desk (see test 6 in
  [doc/Testing Monaco Deck.md](../../doc/Testing%20Monaco%20Deck.md)).

A Monaco remote can do the same job in bridge mode (`rss satbridge <radio> [<channel>]` on its USB console, or
picked in the Deck), on XBee, ESP-NOW, BLE or UDP.

## Hardware and flashing

A Seeed XIAO ESP32-S3 or ESP32-C3. Other ESP32 boards work with a new environment in
[`platformio.ini`](platformio.ini).

| Environment | Board | Serial link |
|---|---|---|
| `xiao_esp32s3` (default) | XIAO ESP32-S3 | USB |
| `xiao_esp32s3_uart` | XIAO ESP32-S3 | UART on D7 (RX) / D6 (TX); USB carries the log |
| `xiao_esp32c3` | XIAO ESP32-C3 | USB |

```
cd apps/SatBridge
pio run -t upload                              # XIAO ESP32-S3, link on USB
pio run -e xiao_esp32s3_uart -t upload         # link on the UART
```

Build options (`build_flags` in [`platformio.ini`](platformio.ini)):

- `SATBRIDGE_BAUD`: UART speed, default 2000000; must match the other end's `MSatProtocol::init()`. Over USB the
  baud rate doesn't matter.
- `SATBRIDGE_TX_DBM`: maximum radio power, default 15 dBm, like the Monaco remotes. Some XIAO ESP32-S3 boards
  send and receive unreliably at the full 20 dBm.
- `SATBRIDGE_UART_RX`, `SATBRIDGE_UART_TX`: the UART pins (set by `xiao_esp32s3_uart`).

## What it says

Every 5 seconds the bridge prints a status line on its USB port: radio channel, TX power, packets forwarded in
each direction, invalid lines and send failures. With the link on USB, these lines go between the packet lines;
`MSatProtocol` ignores everything that isn't a packet line (and can show it, see
`MSatProtocol::setOtherTextCallback()`).

## How it works

The serial line carries one packet per text line: sender or receiver address, the 18-byte Monaco packet, and a
few control lines: from the host `~key` (link keys), `~channel` (move the radio) and `~spectrum` (measure how
busy each channel is, for Monaco Deck's Channels window), from the bridge `~addr` (its own radio address and
channel) and the answers. The format is in [doc/Protocol.md](../../doc/Protocol.md#transports) (Transports, "Sat"),
and in `serializeSatLine()` in [BBRMPacket.h](../../src/MCS/BBRMPacket.h). The host resends its keys every
5 seconds, so a bridge that restarted gets them back.

The code is short: [src/main.cpp](src/main.cpp) sets up the radio and the serial port, the library's `SatBridge`
class ([BBRSatBridge.h](../../src/BBRSatBridge.h)) does the forwarding.
