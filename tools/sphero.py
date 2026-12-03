#!/usr/bin/env python3
"""
Talk to Sphero's Star Wars droids (R2-D2, R2-Q5, BB-9E, BB-8) over Bluetooth LE from a computer, to see what state
they are in: firmware, battery, and the messages they send by themselves. Uses the same protocols as BBRemotes'
SpheroProtocol (src/CommercialBLE/Sphero): API v2 for R2-D2, R2-Q5 and BB-9E, the original API v1 for BB-8.
Nothing here makes a droid drive.

Needs bleak (https://pypi.org/project/bleak/), e.g. in a virtual environment:
    python3 -m venv ~/.venvs/sphero && ~/.venvs/sphero/bin/pip install bleak
    ~/.venvs/sphero/bin/python tools/sphero.py scan

    sphero.py scan [--seconds S]                  which Sphero droids are around
    sphero.py probe [NAME ...]                    which commands each droid knows (questions and lights only)
    sphero.py animations NAME [--first N --last M --pause S]   play animations one by one (API v2), to see which
                                                  number does what
    sphero.py lights [NAME ...] [--step S]        R2-D2 / R2-Q5: go through front, back, logic and holo lights
    sphero.py status [NAME ...] [--listen S]      connect, show device info, firmware and battery; then show the
                                                  droid's own messages for S seconds. NAME: a name or its start
                                                  ("BB-", "D2-A1A4"); without: every droid found.

Droids that sleep don't advertise: wake them first (into the charger and out again, or a tap). On macOS the
terminal app needs Bluetooth permission (System Settings, Privacy & Security, Bluetooth).
"""

import argparse
import asyncio
import sys
import time

try:
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError
except ImportError:
    sys.exit("This needs bleak: pip install bleak (see the top of this file)")

MODELS = {"D2-": ("R2-D2", 2), "Q5-": ("R2-Q5", 2), "GB-": ("BB-9E", 2), "BB-": ("BB-8", 1)}


def model_of(name):
    return MODELS.get((name or "")[:3])


T0 = time.time()


def log(*a):
    print(f"{time.time() - T0:6.1f}s ", *a, flush=True)


# --- standard GATT services both kinds have (some of) ------------------------------------------------------------

BATTERY_LEVEL = "00002a19-0000-1000-8000-00805f9b34fb"
DEVICE_INFO = {"00002a29": "manufacturer", "00002a24": "model number", "00002a25": "serial number",
               "00002a27": "hardware revision", "00002a26": "firmware revision", "00002a28": "software revision"}


async def standard_info(c):
    for s in c.services:
        for ch in s.characteristics:
            key = ch.uuid[:8]
            if key in DEVICE_INFO and "read" in ch.properties:
                try:
                    v = await c.read_gatt_char(ch)
                    print(f"    {DEVICE_INFO[key]:18s} {v.decode(errors='replace').strip(chr(0))}")
                except (BleakError, OSError):
                    pass
    try:
        v = await c.read_gatt_char(BATTERY_LEVEL)
        print(f"    {'battery level':18s} {v[0]} % (Bluetooth battery service; jumps around on a weak battery)")
    except (BleakError, OSError, KeyError, ValueError):
        pass


# --- API v2 (R2-D2, R2-Q5, BB-9E) --------------------------------------------------------------------------------

V2 = lambda x: f"000{x}-574f-4f20-5370-6865726f2121"
V2_INITIAL, V2_CONTROL = V2("20005"), V2("10002")
V2_ERRORS = {0: "ok", 1: "bad device", 2: "bad command (not supported)", 3: "not implemented", 4: "restricted",
             5: "bad data length", 6: "failed", 7: "bad parameter", 8: "busy", 9: "bad target", 10: "target unavailable"}
V2_NAMES = {(0x13, 0x0d): "wake", (0x13, 0x03): "battery voltage", (0x13, 0x04): "battery state",
            (0x13, 0x17): "battery voltage state", (0x11, 0x00): "main app version", (0x11, 0x01): "bootloader version",
            (0x13, 0x11): "woke up?", (0x13, 0x1a): "sleep/wake state?", (0x1a, 0x07): "audio/animation done?",
            (0x17, 0x11): "animatronics state?"}


class V2Droid:
    def __init__(self, client):
        self.c, self.seq, self.buf, self.waiting, self.quiet = client, 0, bytearray(), {}, False

    def packet(self, did, cid, data=b""):
        self.seq = (self.seq + 1) & 0xff
        body = bytes([0x0a, did, cid, self.seq]) + data   # 0x0a: wants an answer, resets the inactivity timer
        body += bytes([(~sum(body)) & 0xff])
        out = bytearray([0x8d])
        for b in body:
            out += bytes([0xab, {0xab: 0x23, 0x8d: 0x05, 0xd8: 0x50}[b]]) if b in (0xab, 0x8d, 0xd8) else bytes([b])
        return bytes(out + b"\xd8")

    def received(self, _, data):   # answers may come split over notifications
        for b in data:
            if b == 0x8d:
                self.buf.clear()
            self.buf.append(b)
            if b == 0xd8:
                self.parse(bytes(self.buf))

    def parse(self, raw):
        p, i = bytearray(), 1
        while i < len(raw) - 1:
            if raw[i] == 0xab and i + 2 < len(raw):
                p.append({0x23: 0xab, 0x05: 0x8d, 0x50: 0xd8}.get(raw[i + 1], raw[i + 1])); i += 2
            else:
                p.append(raw[i]); i += 1
        if len(p) < 5:
            return
        flags, j = p[0], 1
        j += bool(flags & 0x10) + bool(flags & 0x20)
        did, cid, seq = p[j], p[j + 1], p[j + 2]
        j += 3
        name = V2_NAMES.get((did, cid), "")
        if flags & 0x01:   # an answer: error code, data
            err, data = p[j], bytes(p[j + 1:-1])
            fut = self.waiting.pop((did, cid), None)
            if fut and not fut.done():
                fut.set_result((err, data))
        elif not self.quiet:
            log(f"  message {did:02x}/{cid:02x} {name} data {bytes(p[j - 1:-1]).hex()}")

    async def ask(self, did, cid, data=b"", timeout=1.5):
        fut = asyncio.get_running_loop().create_future()
        self.waiting[(did, cid)] = fut
        await self.c.write_gatt_char(V2_CONTROL, self.packet(did, cid, data), response=False)
        try:
            return await asyncio.wait_for(fut, timeout)
        except asyncio.TimeoutError:
            self.waiting.pop((did, cid), None)
            return None, b""

    async def status(self):
        await self.c.write_gatt_char(V2_INITIAL, b"usetheforce...band", response=True)
        await self.c.start_notify(V2_CONTROL, self.received)
        self.quiet = True

        def show(label, ans, fmt):
            err, data = ans
            if err is None: print(f"    {label:18s} no answer")
            elif err != 0: print(f"    {label:18s} {V2_ERRORS.get(err, err)}")
            else: print(f"    {label:18s} {fmt(data)}")

        u16 = lambda d, i=0: int.from_bytes(d[i:i + 2], "big")
        show("wake", await self.ask(0x13, 0x0d), lambda d: "ok")
        await asyncio.sleep(0.5)
        show("main app version", await self.ask(0x11, 0x00), lambda d: f"{u16(d)}.{u16(d, 2)}.{u16(d, 4)}" if len(d) >= 6 else d.hex())
        show("bootloader version", await self.ask(0x11, 0x01), lambda d: f"{u16(d)}.{u16(d, 2)}.{u16(d, 4)}" if len(d) >= 6 else d.hex())
        show("battery voltage", await self.ask(0x13, 0x03), lambda d: f"{u16(d) / 100:.2f} V")
        show("battery state", await self.ask(0x13, 0x04), lambda d: f"{d[0]} (meaning unknown; BB-9E in the charger said 1, the R2s 3)")
        show("voltage state", await self.ask(0x13, 0x17), lambda d: {0: "unknown", 1: "OK", 2: "LOW", 3: "CRITICAL"}.get(d[0], d.hex()))
        self.quiet = False


# --- API v1 (BB-8) -----------------------------------------------------------------------------------------------

V1 = lambda x: f"22bb746f-{x}-7554-2d6f-726568705327"
V1_ERRORS = {0x00: "ok", 0x01: "general error", 0x02: "bad checksum", 0x03: "fragment", 0x04: "bad command",
             0x05: "not supported", 0x06: "bad message", 0x07: "bad parameter", 0x08: "failed", 0x09: "unknown device",
             0x0a: "voltage too low", 0x0b: "illegal page", 0x31: "flash failed", 0x32: "main app corrupt", 0x33: "timeout"}
V1_POWER = {1: "charging", 2: "OK", 3: "LOW", 4: "CRITICAL"}
V1_MESSAGES = {0x01: "power state changed", 0x05: "going to sleep soon", 0x14: "going to sleep (seen on BB-8)"}


class V1Droid:
    def __init__(self, client):
        self.c, self.seq, self.buf, self.waiting, self.quiet = client, 0, bytearray(), {}, False

    def packet(self, did, cid, data=b""):
        self.seq = (self.seq + 1) & 0xff
        body = bytes([did, cid, self.seq, len(data) + 1]) + data
        return b"\xff\xff" + body + bytes([(~sum(body)) & 0xff])

    def received(self, _, data):
        self.buf += data
        while True:
            i = next((k for k in range(len(self.buf) - 1) if self.buf[k] == 0xff and self.buf[k + 1] in (0xff, 0xfe)), None)
            if i is None or len(self.buf) - i < 5:
                return
            msg = self.buf[i + 1] == 0xfe
            dlen = int.from_bytes(self.buf[i + 3:i + 5], "big") if msg else self.buf[i + 4]
            if len(self.buf) - i < 5 + dlen:
                return
            data = bytes(self.buf[i + 5:i + 4 + dlen])   # without the checksum
            if msg:
                mid = self.buf[i + 2]
                extra = f": {V1_POWER.get(data[0], data[0])}" if mid == 0x01 and data else ""
                if not self.quiet or mid in (0x01, 0x14):
                    log(f"  message {mid:02x} {V1_MESSAGES.get(mid, '')}{extra} data {data.hex()}")
            else:
                code, seq = self.buf[i + 2], self.buf[i + 3]
                fut = self.waiting.pop(seq, None)
                if fut and not fut.done():
                    fut.set_result((code, data))
            del self.buf[:i + 5 + dlen]

    async def ask(self, did, cid, data=b"", timeout=1.5):
        pkt = self.packet(did, cid, data)
        fut = asyncio.get_running_loop().create_future()
        self.waiting[self.seq] = fut
        await self.c.write_gatt_char(V1("2ba1"), pkt, response=False)
        try:
            return await asyncio.wait_for(fut, timeout)
        except asyncio.TimeoutError:
            self.waiting.pop(self.seq, None)
            return None, b""

    async def status(self):
        # the answers characteristic refuses subscriptions until the anti-DoS unlock
        await self.c.write_gatt_char(V1("2bbd"), b"011i3", response=True)
        await self.c.write_gatt_char(V1("2bb2"), b"\x07", response=True)
        await self.c.write_gatt_char(V1("2bbf"), b"\x01", response=True)
        await asyncio.sleep(0.3)
        await self.c.start_notify(V1("2ba6"), self.received)
        self.quiet = True

        def show(label, ans, fmt):
            code, data = ans
            if code is None: print(f"    {label:18s} no answer (asleep?)")
            elif code != 0: print(f"    {label:18s} {V1_ERRORS.get(code, hex(code))}")
            else: print(f"    {label:18s} {fmt(data)}")

        def versions(d):   # record version, model, hardware, main app version and revision, bootloader (nibbles), ...
            if len(d) < 6: return d.hex()
            v = f"model {d[1]}, hardware {d[2]}, main app {d[3]}.{d[4]}, bootloader {d[5] >> 4}.{d[5] & 15}"
            return v + (f", API {d[8]}.{d[9]}" if len(d) >= 10 else "")

        def power(d):
            if len(d) < 8: return d.hex()
            return (f"{V1_POWER.get(d[1], d[1])}, {int.from_bytes(d[2:4], 'big') / 100:.2f} V, "
                    f"{int.from_bytes(d[4:6], 'big')} charges, awake {int.from_bytes(d[6:8], 'big')} s")

        show("ping", await self.ask(0x00, 0x01), lambda d: "ok")
        show("versions", await self.ask(0x00, 0x02), versions)
        show("power state", await self.ask(0x00, 0x20), power)
        await self.ask(0x00, 0x21, b"\x01")   # tell power state changes
        self.quiet = False


# --- probe: which commands a droid knows ------------------------------------------------------------------------
# Only questions, lights and "this way is forward": nothing moves. Command IDs from the open-source Sphero libraries
# (spherov2 for API v2, Sphero's API v1 documentation); "bad command" means the droid doesn't know it.

V2_PROBE = [
    (0x10, 0x00, b"\x01\x02\x03", "echo"),
    (0x11, 0x00, b"", "main app version"), (0x11, 0x01, b"", "bootloader version"),
    (0x11, 0x03, b"", "board revision"), (0x11, 0x06, b"", "MAC address"), (0x11, 0x38, b"", "SKU"),
    (0x13, 0x03, b"", "battery voltage"), (0x13, 0x04, b"", "battery state"), (0x13, 0x10, b"", "battery percentage"),
    (0x13, 0x17, b"", "battery voltage state"),
    (0x16, 0x06, b"", "reset heading (this way is forward)"),
    (0x17, 0x14, b"", "head position"), (0x17, 0x2b, b"", "stop animation"),
    (0x1a, 0x0e, b"\x00\x80\xff", "LEDs by mask: holoprojector on"), (0x1a, 0x0e, b"\x00\x80\x00", "LEDs by mask: holoprojector off"),
    (0x1a, 0x0e, b"\x00\x07\xff\x00\x00", "LEDs by mask: front logic display red"), (0x1a, 0x0e, b"\x00\x07\x00\x00\x00", "LEDs by mask: front off"),
    (0x1a, 0x1c, b"\x01\xff", "LEDs by 8-bit mask (BB-9E?)"),
    (0x18, 0x0f, b"", "sensor: get ambient light"),
]
V1_PROBE = [
    (0x00, 0x01, b"", "ping"), (0x00, 0x02, b"", "versions"), (0x00, 0x11, b"", "Bluetooth info"),
    (0x00, 0x20, b"", "power state"), (0x00, 0x23, b"", "voltage trip points"),
    (0x02, 0x01, b"\x00\x00", "set heading (this way is forward)"), (0x02, 0x02, b"\x01", "stabilization on"),
    (0x02, 0x07, b"", "chassis ID"), (0x02, 0x15, b"", "read locator"), (0x02, 0x22, b"", "get RGB LED"),
    (0x02, 0x20, b"\x00\x00\xff\x00", "set RGB LED blue"), (0x02, 0x21, b"\xff", "back LED on"),
    (0x02, 0x36, b"", "permanent option flags"), (0x02, 0x38, b"", "temporary option flags"),
    (0x02, 0x56, b"", "macro status"),
]


async def probe_one(d):
    model, api = model_of(d.name)
    print(f"\n== {d.name}: {model}, API v{api}")
    try:
        async with BleakClient(d, timeout=15) as c:
            if api == 2:
                if not any(s.uuid.startswith("00010001") for s in c.services):
                    print("    no control service (low-power state): try again"); return
                droid = V2Droid(c)
                await c.write_gatt_char(V2_INITIAL, b"usetheforce...band", response=True)
                await c.start_notify(V2_CONTROL, droid.received)
                droid.quiet = True
                await droid.ask(0x13, 0x0d); await asyncio.sleep(0.5)
                for did, cid, data, label in V2_PROBE:
                    err, ans = await droid.ask(did, cid, data)
                    res = "no answer" if err is None else V2_ERRORS.get(err, err) + (f"  data {ans.hex()}" if ans else "")
                    print(f"    {did:02x}/{cid:02x} {label:40s} {res}")
                    await asyncio.sleep(0.2)
            else:
                droid = V1Droid(c)
                await c.write_gatt_char(V1("2bbd"), b"011i3", response=True)
                await c.write_gatt_char(V1("2bb2"), b"\x07", response=True)
                await c.write_gatt_char(V1("2bbf"), b"\x01", response=True)
                await asyncio.sleep(0.3)
                await c.start_notify(V1("2ba6"), droid.received)
                droid.quiet = True
                # fast: a BB-8 with a weak battery falls asleep after two seconds
                loop, futs = asyncio.get_running_loop(), []
                for did, cid, data, label in V1_PROBE:
                    pkt = droid.packet(did, cid, data)
                    fut = loop.create_future(); droid.waiting[droid.seq] = fut; futs.append(fut)
                    await c.write_gatt_char(V1("2ba1"), pkt, response=False)
                    await asyncio.sleep(0.05)
                await asyncio.sleep(1.5)
                for (did, cid, data, label), fut in zip(V1_PROBE, futs):
                    if fut.done():
                        code, ans = fut.result()
                        res = V1_ERRORS.get(code, hex(code)) + (f"  data {ans.hex()}" if ans else "")
                    else: res = "no answer"
                    print(f"    {did:02x}/{cid:02x} {label:40s} {res}")
    except (BleakError, asyncio.TimeoutError, OSError) as e:
        print(f"    lost: {e}")


async def probe(names, seconds):
    droids = await scan(seconds)
    if names: droids = [d for d in droids if any(d.name.startswith(n) for n in names)]
    for d in sorted(droids, key=lambda d: d.name):
        await probe_one(d)


async def animations(name, first, last, pause, seconds):
    droids = [d for d in await scan(seconds) if d.name.startswith(name)]
    if not droids: print(f"  {name} not found"); return
    d = droids[0]
    model, api = model_of(d.name)
    if api != 2: print("  animations: API v2 droids only (R2-D2, R2-Q5, BB-9E)"); return
    async with BleakClient(d, timeout=15) as c:
        droid = V2Droid(c)
        await c.write_gatt_char(V2_INITIAL, b"usetheforce...band", response=True)
        await c.start_notify(V2_CONTROL, droid.received)
        await droid.ask(0x13, 0x0d); await asyncio.sleep(1)
        for n in range(first, last + 1):
            err, _ = await droid.ask(0x17, 0x05, n.to_bytes(2, "big"))
            log(f"animation {n}: {'no answer' if err is None else V2_ERRORS.get(err, err)}")
            if err == 0:
                end = time.time() + pause   # keep it awake while it plays
                while time.time() < end:
                    await asyncio.sleep(1); await droid.ask(0x13, 0x03, timeout=0.5)


# R2 class LEDs by 16-bit mask (spherov2's order): bits 0-2 front red/green/blue, 3 logic displays, 4-6 back
# red/green/blue, 7 holoprojector; the data has one byte per set bit, lowest bit first
R2_LIGHTS = [("front red", 0x0007, b"\xff\x00\x00"), ("front green", 0x0007, b"\x00\xff\x00"),
             ("front blue", 0x0007, b"\x00\x00\xff"), ("front off", 0x0007, b"\x00\x00\x00"),
             ("back red", 0x0070, b"\xff\x00\x00"), ("back off", 0x0070, b"\x00\x00\x00"),
             ("logic displays on", 0x0008, b"\xff"), ("logic displays off", 0x0008, b"\x00"),
             ("holoprojector on", 0x0080, b"\xff"), ("holoprojector off", 0x0080, b"\x00")]


async def lights(names, step, seconds):
    droids = [d for d in await scan(seconds) if model_of(d.name)[1] == 2 and d.name[:3] in ("D2-", "Q5-")]
    if names: droids = [d for d in droids if any(d.name.startswith(n) for n in names)]
    order = {"D2-": 0, "Q5-": 1}
    for d in sorted(droids, key=lambda d: order[d.name[:3]]):
        print(f"\n== {d.name}: {model_of(d.name)[0]}")
        try:
            async with BleakClient(d, timeout=15) as c:
                droid = V2Droid(c)
                await c.write_gatt_char(V2_INITIAL, b"usetheforce...band", response=True)
                await c.start_notify(V2_CONTROL, droid.received)
                droid.quiet = True
                await droid.ask(0x13, 0x0d); await asyncio.sleep(1)
                for i, (label, mask, values) in enumerate(R2_LIGHTS, 1):
                    err, _ = await droid.ask(0x1a, 0x0e, mask.to_bytes(2, "big") + values)
                    log(f"{i:2d}. {label:20s} {'no answer' if err is None else V2_ERRORS.get(err, err)}")
                    await asyncio.sleep(step)
        except (BleakError, asyncio.TimeoutError, OSError) as e:
            print(f"    lost: {e}")


# --- commands ----------------------------------------------------------------------------------------------------

async def scan(seconds):
    seen = await BleakScanner.discover(timeout=seconds, return_adv=True)
    found = [(d, a) for d, a in seen.values() if model_of(d.name)]
    for d, a in sorted(found, key=lambda x: x[0].name):
        m = model_of(d.name)
        print(f"  {d.name:10s} {m[0]:6s} API v{m[1]}  signal {a.rssi} dBm  {d.address}")
    if not found:
        print("  no Sphero droids found (asleep? wake them: into the charger and out again)")
    return [d for d, _ in found]


async def status_one(d, listen):
    model, api = model_of(d.name)
    print(f"\n== {d.name}: {model}, API v{api}")
    for attempt in range(2):
        try:
            async with BleakClient(d, timeout=15) as c:
                if api == 2 and not any(s.uuid.startswith("00010001") for s in c.services):
                    # seen on BB-9E: a low-power state with only the initial service; unlocking brings it up
                    print("    no control service (low-power state): unlocking and connecting again")
                    await c.write_gatt_char(V2_INITIAL, b"usetheforce...band", response=True)
                    await asyncio.sleep(2)
                    continue
                await standard_info(c)
                droid = V1Droid(c) if api == 1 else V2Droid(c)
                await droid.status()
                if listen > 0:
                    log(f"listening {listen:.0f} s for its own messages (pinging to keep it busy)")
                    end = time.time() + listen
                    while time.time() < end and c.is_connected:
                        if api == 1: code, _ = await droid.ask(0x00, 0x01, timeout=1)
                        else: code, _ = await droid.ask(0x13, 0x03, timeout=1)
                        if code is None: log("  no answer to the ping")
                        await asyncio.sleep(1)
                    if not c.is_connected: log("  disconnected")
                return
        except (BleakError, asyncio.TimeoutError, OSError) as e:
            print(f"    lost: {e}")
            return
    print("    the control service didn't come up")


async def status(names, listen, seconds):
    droids = await scan(seconds)
    if names:
        droids = [d for d in droids if any(d.name.startswith(n) for n in names)]
        if not droids:
            print(f"  none of {', '.join(names)} found")
    for d in sorted(droids, key=lambda d: d.name):
        await status_one(d, listen)


def main():
    ap = argparse.ArgumentParser(description="Status of Sphero's Star Wars droids over Bluetooth LE (nothing drives).")
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("scan", help="which Sphero droids are around")
    s.add_argument("--seconds", type=float, default=8, help="how long to scan (default 8)")
    st = sub.add_parser("status", help="device info, firmware, battery; optionally the droid's own messages")
    st.add_argument("names", nargs="*", help="droid names or their start, e.g. BB- or D2-A1A4 (default: all found)")
    st.add_argument("--listen", type=float, default=0, help="then show its own messages for this many seconds")
    st.add_argument("--seconds", type=float, default=8, help="how long to scan first (default 8)")
    pr = sub.add_parser("probe", help="which commands a droid knows (questions and lights only, nothing moves)")
    pr.add_argument("names", nargs="*", help="droid names or their start (default: all found)")
    pr.add_argument("--seconds", type=float, default=8, help="how long to scan first (default 8)")
    an = sub.add_parser("animations", help="play animations one by one (API v2: R2-D2, R2-Q5, BB-9E)")
    an.add_argument("name", help="droid name or its start, e.g. D2-")
    an.add_argument("--first", type=int, default=0)
    an.add_argument("--last", type=int, default=10)
    an.add_argument("--pause", type=float, default=6, help="seconds per animation (default 6)")
    an.add_argument("--seconds", type=float, default=8, help="how long to scan first (default 8)")
    li = sub.add_parser("lights", help="R2-D2 / R2-Q5: go through the lights one by one")
    li.add_argument("names", nargs="*", help="droid names or their start (default: both R2s)")
    li.add_argument("--step", type=float, default=3, help="seconds per step (default 3)")
    li.add_argument("--seconds", type=float, default=8, help="how long to scan first (default 8)")
    a = ap.parse_args()
    try:
        if a.cmd == "scan":
            asyncio.run(scan(a.seconds))
        elif a.cmd == "lights":
            asyncio.run(lights(a.names, a.step, a.seconds))
        elif a.cmd == "probe":
            asyncio.run(probe(a.names, a.seconds))
        elif a.cmd == "animations":
            asyncio.run(animations(a.name, a.first, a.last, a.pause, a.seconds))
        else:
            asyncio.run(status(a.names, a.listen, a.seconds))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
