#!/usr/bin/env python3
"""Drives two boards running the ESP-NOW probe firmware through the encryption scenarios and prints what
arrives. Usage: ~/.platformio/penv/bin/python probe.py PORT_A PORT_B"""
import sys, time, serial

K1, K2 = "11" * 16, "22" * 16

class Board:
    def __init__(self, port):
        self.s = serial.Serial(port, 115200, timeout=0.1)
        time.sleep(0.5); self.s.reset_input_buffer()
        self.mac = self.cmd("mac").split()[1].lower()
    def cmd(self, c, wait=0.3):
        self.s.write((c + "\n").encode())
        end, out = time.time() + wait, []
        while time.time() < end:
            l = self.s.readline().decode(errors="replace").strip()
            if l: out.append(l)
        ok = [l for l in out if l.startswith(("OK", "ERR"))]
        self.pending = [l for l in out if l.startswith("RX")]
        return ok[0] if ok else "(no answer)"
    def rx(self, wait=0.4):
        end, out = time.time() + wait, list(getattr(self, "pending", []))
        while time.time() < end:
            l = self.s.readline().decode(errors="replace").strip()
            if l.startswith("RX"): out.append(l)
        self.pending = []
        return out

def exchange(a, b, label):
    a.cmd(f"send {b.mac} {label}-a2b"); ra = b.rx()
    b.cmd(f"send {a.mac} {label}-b2a"); rb = a.rx()
    got_ab = any(f"{label}-a2b" in l for l in ra); got_ba = any(f"{label}-b2a" in l for l in rb)
    print(f"{label:<40} A->B {'received' if got_ab else 'LOST':<9} B->A {'received' if got_ba else 'LOST'}")
    return got_ab, got_ba

a, b = Board(sys.argv[1]), Board(sys.argv[2])
print("A", a.mac, " B", b.mac)
for x in (a, b): print(x.cmd("pmk " + "33" * 16))

def peers(ea, ka, eb, kb):
    a.cmd(f"peer {b.mac} {ea} {ka}"); b.cmd(f"peer {a.mac} {eb} {kb}")

peers(0, "", 0, ""); exchange(a, b, "1 both plain")
peers(1, K1, 0, ""); exchange(a, b, "2 A encrypted (K1), B plain")
peers(1, K1, 1, K1); exchange(a, b, "3 both encrypted, same key")
peers(1, K1, 1, K2); exchange(a, b, "4 both encrypted, different keys")
peers(1, K1, 1, K1)
b.cmd("send ff bcast5"); r = a.rx(); print(f"{'5 broadcast from B, A has B encrypted':<40} {'received' if any('bcast5' in l for l in r) else 'LOST'}")
a.cmd(f"del {b.mac}"); b.cmd(f"send {a.mac} nopeer6"); r = a.rx()
print(f"{'6 B encrypted -> A without B as peer':<40} {'received: ' + r[0] if r else 'LOST'}")
a.cmd(f"del {b.mac}"); b.cmd(f"peer {a.mac} 0 ''"); b.cmd(f"send {a.mac} plain7"); r = a.rx()
print(f"{'7 B plain -> A without B as peer':<40} {'received' if r else 'LOST'}")
print(a.cmd("maxenc", 1.0))
print(a.cmd("pbkdf2 correct horse battery", 8.0))
