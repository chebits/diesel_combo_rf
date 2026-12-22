"""Follow a live rtl_tcp stream and yield decoded frames (receive only).

Pure Python (no numpy), so it needs a real computer next to the network, not the phone.
"""

from __future__ import annotations

import math
import socket
import struct
import time
from typing import Iterator, Tuple

from . import framing, iq, phy
from .framing import Frame

STRIDE = 16


def _recv_exact(s: socket.socket, n: int) -> bytes:
    out = bytearray()
    while len(out) < n:
        d = s.recv(n - len(out))
        if not d:
            raise EOFError("stream closed")
        out += d
    return bytes(out)


def _bursts(buf: bytes, rate: float):
    n = len(buf) // 2
    mags = [math.hypot(buf[2 * i] - 127.5, buf[2 * i + 1] - 127.5) / 127.5 for i in range(0, n, STRIDE)]
    if len(mags) < 100:
        return []
    thr = max(8.0 * sorted(mags)[len(mags) // 2], 0.03)
    out, cur, last = [], None, 0
    gap = int(0.0004 * rate)
    for k, m in enumerate(mags):
        i = k * STRIDE
        if m > thr:
            if cur is None:
                cur = i
            last = i
        elif cur is not None and i - last > gap:
            if (last - cur) / rate >= 0.002:
                out.append((cur, last + STRIDE))
            cur = None
    if cur is not None and (last - cur) / rate >= 0.002:
        out.append((cur, last + STRIDE))
    return out


def frames(host: str, port: int, freq: int = 409_976_000,
           rate: int = 1_024_000, gain_tenths: int = 40) -> Iterator[Tuple[float, Frame]]:
    """Yield (wall_clock_time, Frame) for every CRC-good frame. Raises EOFError/OSError when the
    stream drops; the caller decides whether to reconnect."""
    s = socket.create_connection((host, port), timeout=15)
    try:
        _recv_exact(s, 12)  # "RTL0" + tuner type + gain count
        for cmd, val in ((0x02, rate), (0x01, freq), (0x03, 1), (0x04, gain_tenths)):
            s.sendall(struct.pack(">BI", cmd, val))
        buf = bytearray()
        base = 0
        seen: set = set()
        keep = int(3.0 * rate)
        while True:
            buf += _recv_exact(s, rate)  # ~0.5 s of 8-bit IQ
            if len(buf) // 2 > keep:
                drop = len(buf) // 2 - keep
                del buf[: drop * 2]
                base += drop
            nsamp = len(buf) // 2
            now = time.time()
            for st, en in _bursts(bytes(buf), rate):
                if en > nsamp - 3000:
                    continue
                key = base + st
                if any(abs(key - k) < 400 for k in seen):
                    continue
                seen.add(key)
                seg = iq.trim_to_signal(iq.cu8_to_complex(bytes(buf[max(0, st - 512) * 2 : (en + 512) * 2])))
                try:
                    d = phy.demodulate(seg, float(rate))
                except ValueError:
                    continue
                if d.coherence < 0.8:
                    continue
                wall = now - (nsamp - en) / rate
                for f in framing.find_frames(d.bits):
                    if f.crc_ok:
                        yield wall, f
            seen = {k for k in seen if k > base - 10_000}
    finally:
        s.close()
