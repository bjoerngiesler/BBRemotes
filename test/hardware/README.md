# Hardware tests

These tests run on a real board and are **not** part of normal builds: library users only compile
[`src/`](../../src/), and nothing here is built unless you run it explicitly. Each test is a standalone PlatformIO
project; [`run.py`](run.py) flashes it, reads the board's serial output, and exits with 0 (passed) or 1.

```
~/.platformio/penv/bin/python test/hardware/run.py storage
```

Options: `--port /dev/cu.usbmodemXXXX` (default: the single connected Espressif USB device),
`--timeout SECONDS`, `--no-upload` (only read the output of an already flashed test).

## Tests

- **storage** (ESP32, configured for the Seeed XIAO ESP32-S3): per-block protocol storage with real
  NVS. Phase 1 stores `ProtocolFactory::maxProtocolSlots()` protocols and restarts the chip; phase 2
  verifies all of them after the real reboot, corrupts one block directly in flash (only that protocol
  may be lost), and tests erasing. Prints timings and heap use. Uses its own NVS namespace `bbrtest`
  and cleans it up at the end. **Flashing replaces the board's partition table and firmware.**
- **espnow_probe** (two ESP32 boards): ESP-NOW encryption scenarios and the limit of encrypted peers. Run it with
  `probe.py PORT_A PORT_B`, not with `run.py`.

## Board notes

- Some boards (e.g. older XIAO ESP32-S3) don't enter the bootloader or restart automatically. If the
  upload fails, hold BOOT, press RESET, release BOOT, then run again; after flashing, press RESET once.
- The app partition must start at 0x10000 -- PlatformIO flashes the app there regardless of the
  partition table.
- For another ESP32 board, add an `[env:...]` with its `board` to the test's `platformio.ini`.
