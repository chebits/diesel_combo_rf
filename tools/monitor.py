"""Follow a live rtl_tcp stream and print only what changes.

    PYTHONPATH=src python3 -u tools/monitor.py 192.168.1.159 1234 [--freq 409976000]

Prints KEY lines for remote command frames (code != 0), CHANGE lines when rpm / PA /
temperature move (or the voltage by >= 0.2 V), and QUIET / ACTIVE when frames stop or
resume. Receive only; it never sends anything but the rtl_tcp tuning commands.
"""
import argparse
import math
import socket
import struct
import sys
import time

from diesel_combo_rf import framing, iq, messages, phy

ap = argparse.ArgumentParser()
ap.add_argument("host")
ap.add_argument("port", type=int)
ap.add_argument("--freq", type=int, default=409_976_000)
ap.add_argument("--rate", type=int, default=1_024_000)
ap.add_argument("--gain", type=int, default=40, help="tenths of a dB")
a = ap.parse_args()

RATE = float(a.rate)
STRIDE = 16
KEEP = int(3.0 * RATE)  # samples kept in the buffer


def recv_exact(s, n):
    out = bytearray()
    while len(out) < n:
        d = s.recv(n - len(out))
        if not d:
            raise EOFError("stream closed")
        out += d
    return bytes(out)


def bursts(buf):
    n = len(buf) // 2
    mags = [math.hypot(buf[2 * i] - 127.5, buf[2 * i + 1] - 127.5) / 127.5 for i in range(0, n, STRIDE)]
    if len(mags) < 100:
        return []
    thr = max(8.0 * sorted(mags)[len(mags) // 2], 0.03)
    out, cur, last = [], None, 0
    gap = int(0.0004 * RATE)
    for k, m in enumerate(mags):
        i = k * STRIDE
        if m > thr:
            if cur is None:
                cur = i
            last = i
        elif cur is not None and i - last > gap:
            if (last - cur) / RATE >= 0.002:
                out.append((cur, last + STRIDE))
            cur = None
    if cur is not None and (last - cur) / RATE >= 0.002:
        out.append((cur, last + STRIDE))
    return out


s = socket.create_connection((a.host, a.port), timeout=15)
recv_exact(s, 12)
for cmd, val in ((0x02, a.rate), (0x01, a.freq), (0x03, 1), (0x04, a.gain)):
    s.sendall(struct.pack(">BI", cmd, val))
print(f"monitor: streaming {a.host}:{a.port} at {a.freq} Hz, waiting for frames", flush=True)

buf = bytearray()
base = 0  # absolute sample index of buf[0]
seen = set()
last_status = None
last_v = None
last_frame_wall = time.time()
quiet = False
while True:
    try:
        buf += recv_exact(s, int(RATE) * 2 // 2)  # ~0.5 s
    except Exception as e:  # noqa: BLE001
        print(f"STREAM LOST: {e}", flush=True)
        sys.exit(1)
    if len(buf) // 2 > KEEP:
        drop = len(buf) // 2 - KEEP
        del buf[: drop * 2]
        base += drop
    nsamp = len(buf) // 2
    now = time.time()
    for st, en in bursts(bytes(buf)):
        if en > nsamp - 3000:
            continue  # may still be growing
        key = base + st
        if any(abs(key - k) < 400 for k in seen):
            continue
        seen.add(key)
        seg = iq.trim_to_signal(iq.cu8_to_complex(bytes(buf[(max(0, st - 512)) * 2 : (en + 512) * 2])))
        try:
            d = phy.demodulate(seg, RATE)
        except ValueError:
            continue
        if d.coherence < 0.8:
            continue
        wall = now - (nsamp - en) / RATE
        stamp = time.strftime("%H:%M:%S", time.localtime(wall))
        for f in framing.find_frames(d.bits):
            if not f.crc_ok:
                continue
            last_frame_wall = wall
            if quiet:
                quiet = False
                print(f"{stamp} ACTIVE again", flush=True)
            k = messages.kind(f)
            if k == "command":
                code = messages.command_code(f)
                if code:
                    print(f"{stamp} KEY code={code:02x}", flush=True)
            elif k == "status":
                m = messages.parse_status(f)
                cur = (m.fan_rpm, m.pa, m.temperature_c)
                if last_status is None:
                    print(f"{stamp} STATUS rpm={m.fan_rpm} PA={m.pa} T={m.temperature_c}C V={m.voltage_v:.2f}", flush=True)
                    last_v = m.voltage_v
                elif cur != last_status or abs(m.voltage_v - last_v) >= 0.2:
                    print(f"{stamp} CHANGE rpm {last_status[0]}->{m.fan_rpm} PA {last_status[1]}->{m.pa} "
                          f"T {last_status[2]}->{m.temperature_c}C V={m.voltage_v:.2f}", flush=True)
                    last_v = m.voltage_v
                last_status = cur
    seen = {k for k in seen if k > base - 10_000}
    if not quiet and time.time() - last_frame_wall > 20:
        quiet = True
        print(f"{time.strftime('%H:%M:%S')} QUIET 20s (remote asleep, or link lost)", flush=True)
