#!/usr/bin/env python3
"""UDP round trips to a board running an echo (e.g. NewDODroid's wifitest firmware): loss and latency.

    python3 tools/wifi_rtt.py [--host 192.168.4.1] [--port 7777] [--rate 50] [--seconds 30]

Sends 18-byte packets (the size of a Monaco packet) at --rate per second, each with a sequence number and a send
time, and matches the echoes. Prints a line per second (sent, lost, median and worst round trip in that second)
and a summary with percentiles at the end. A packet counts as lost if no echo arrives within 1 s.
"""
import argparse, socket, struct, time

def pct(sorted_vals, p):
    if not sorted_vals: return float("nan")
    return sorted_vals[min(len(sorted_vals) - 1, int(p / 100 * len(sorted_vals)))]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="192.168.4.1")
    ap.add_argument("--port", type=int, default=7777)
    ap.add_argument("--rate", type=float, default=50)
    ap.add_argument("--seconds", type=float, default=30)
    a = ap.parse_args()

    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setblocking(False)
    pending = {}            # seq -> send time
    rtts, sec_rtts = [], []
    sent = lost = late = 0
    sec_sent = sec_lost = 0
    seq = 0
    t0 = time.monotonic()
    next_send = t0
    next_report = t0 + 1
    end = t0 + a.seconds
    print(f"{a.host}:{a.port}, {a.rate:g} packets/s for {a.seconds:g} s")
    while True:
        now = time.monotonic()
        if now < end and now >= next_send:
            pkt = struct.pack("<Id", seq, now) + b"\0" * 6      # 18 bytes
            try:
                s.sendto(pkt, (a.host, a.port))
            except OSError as e:
                print("send failed:", e)
            pending[seq] = now
            seq += 1; sent += 1; sec_sent += 1
            next_send += 1 / a.rate
        try:
            while True:
                data, _ = s.recvfrom(64)
                if len(data) < 12: continue
                rseq, ts = struct.unpack("<Id", data[:12])
                if rseq in pending:
                    del pending[rseq]
                    r = (time.monotonic() - ts) * 1000
                    rtts.append(r); sec_rtts.append(r)
                else:
                    late += 1     # arrived after it was counted as lost
        except BlockingIOError:
            pass
        now = time.monotonic()
        for k in [k for k, ts in pending.items() if now - ts > 1.0]:
            del pending[k]; lost += 1; sec_lost += 1
        if now >= next_report and now < end + 1.5:
            sr = sorted(sec_rtts)
            print(f"{now - t0:5.0f} s  sent {sec_sent:3d}  lost {sec_lost:3d}  median {pct(sr, 50):6.1f} ms  worst {sr[-1] if sr else float('nan'):7.1f} ms")
            sec_rtts.clear(); sec_sent = sec_lost = 0
            next_report += 1
        if now > end + 1.2 and not pending: break
        if now > end + 1.5: break
        time.sleep(0.0005)
    r = sorted(rtts)
    print(f"\nsent {sent}, echoed {len(r)}, lost {lost} ({100 * lost / max(1, sent):.1f} %), late {late}")
    if r:
        print(f"round trip: min {r[0]:.1f}  median {pct(r, 50):.1f}  90% {pct(r, 90):.1f}  99% {pct(r, 99):.1f}  max {r[-1]:.1f} ms")
        print(f"over 30 ms: {100 * sum(1 for x in r if x > 30) / len(r):.1f} %,  over 100 ms: {100 * sum(1 for x in r if x > 100) / len(r):.1f} %")

if __name__ == "__main__":
    main()
