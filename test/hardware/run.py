#!/usr/bin/env python3
"""Run a BBRemotes hardware test on a connected board.

Usage (with PlatformIO's Python, which has pyserial):
    ~/.platformio/penv/bin/python test/hardware/run.py <test> [--port PORT] [--timeout SECONDS] [--no-upload]

Builds and flashes test/hardware/<test>, then reads the board's serial output until the test prints
"ALL DONE". Exit code 0 if it printed "RESULT PASSED", 1 otherwise. See README.md.
"""
import argparse, os, shutil, subprocess, sys, time

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.exit("pyserial missing -- run this with ~/.platformio/penv/bin/python")

HERE = os.path.dirname(os.path.abspath(__file__))
ESPRESSIF_VID = 0x303A


def find_pio():
    pio = shutil.which("pio") or os.path.expanduser("~/.platformio/penv/bin/pio")
    if not os.path.exists(pio):
        sys.exit("PlatformIO (pio) not found")
    return pio


def find_port():
    ports = [p.device for p in list_ports.comports() if p.vid == ESPRESSIF_VID]
    if len(ports) != 1:
        sys.exit(f"Found {len(ports)} Espressif USB devices ({ports}); pass --port")
    return ports[0]


def read_until_done(port, timeout):
    """Print serial output until 'ALL DONE'; reconnect when the board restarts (USB re-enumerates)."""
    end, ser, passed = time.time() + timeout, None, False
    while time.time() < end:
        try:
            if ser is None:
                ser = serial.Serial(port, 115200, timeout=0.5)
            line = ser.readline().decode(errors="replace").rstrip()
            if not line:
                continue
            print(line, flush=True)
            if line.startswith("RESULT PASSED"):
                passed = True
            if line.startswith("ALL DONE"):
                return passed
        except (serial.SerialException, OSError):
            if ser:
                ser.close()
            ser = None
            time.sleep(0.3)
    print(f"TIMEOUT after {timeout} s -- did the board start? Some boards need RESET pressed after flashing.")
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("test", help="test project under test/hardware, e.g. 'storage'")
    ap.add_argument("--port", help="serial port (default: the single connected Espressif USB device)")
    ap.add_argument("--timeout", type=float, default=180)
    ap.add_argument("--no-upload", action="store_true", help="don't flash, only read the output")
    args = ap.parse_args()

    project = os.path.join(HERE, args.test)
    if not os.path.exists(os.path.join(project, "platformio.ini")):
        sys.exit(f"No test project at {project}")
    port = args.port or find_port()

    if not args.no_upload:
        print(f"Flashing {args.test} to {port} ...", flush=True)
        r = subprocess.run([find_pio(), "run", "-d", project, "-t", "upload", "--upload-port", port])
        if r.returncode != 0:
            sys.exit("Upload failed -- if the board doesn't enter its bootloader by itself, hold BOOT, "
                     "press RESET, release BOOT, and try again.")
        print("Flashed. If no output appears, press RESET once.", flush=True)

    sys.exit(0 if read_until_done(port, args.timeout) else 1)


if __name__ == "__main__":
    main()
