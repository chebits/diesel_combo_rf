"""Link-layer framing of the diesel combo heater remote protocol.

Over the air (after GFSK demodulation, 50 kbaud, '1' = upper tone)::

    0000 | 0x2D x N (preamble, N ~ 8) | 0x2D 0xD4 (sync word) | Manchester( frame ) | 0000
    frame = len | channel | id | payload ... | crc_hi | crc_lo

* the sync word is the CC1101 / CMT2300A default 0x2DD4;
* the frame bytes are Manchester coded, MSB first, ``01`` = 1 and ``10`` = 0;
* ``len`` counts the bytes after itself, *without* the two CRC bytes;
* the CRC is CRC-16 poly 0x1021, init 0x2345, no reflection, xorout 0, big endian,
  over ``len`` .. last payload byte.

Everything above is measured (see docs/PROTOCOL.md); what the payload bytes *mean* is
mostly not known yet.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import List, Optional

SYNC_WORD = 0x2DD4
SYNC_BITS = format(SYNC_WORD, "016b")  # '0010110111010100'
PREAMBLE_UNIT = "00101101"  # 0x2D, repeated
CRC_POLY = 0x1021
CRC_INIT = 0x2345


def crc16(data: bytes, init: int = CRC_INIT) -> int:
    reg = init
    for byte in data:
        reg ^= byte << 8
        for _ in range(8):
            reg = ((reg << 1) ^ CRC_POLY) & 0xFFFF if reg & 0x8000 else (reg << 1) & 0xFFFF
    return reg


def manchester_decode(bits: str, start: int = 0) -> str:
    """Decode pairs ``01`` -> 1 and ``10`` -> 0 from ``start``; stops at the first
    invalid pair (``00`` / ``11``), which is where the frame ends."""
    out: List[str] = []
    for i in range(start, len(bits) - 1, 2):
        pair = bits[i : i + 2]
        if pair == "01":
            out.append("1")
        elif pair == "10":
            out.append("0")
        else:
            break
    return "".join(out)


def manchester_encode(data: bytes) -> str:
    return "".join("01" if (byte >> (7 - k)) & 1 else "10" for byte in data for k in range(8))


def bits_to_bytes(bits: str) -> bytes:
    usable = len(bits) // 8 * 8
    return bytes(int(bits[i : i + 8], 2) for i in range(0, usable, 8))


@dataclass(frozen=True)
class Frame:
    """One decoded frame. ``length`` is the on-air length byte."""

    channel: int
    ident: int
    payload: bytes  # bytes after id, before the CRC
    crc: int
    crc_ok: bool

    @property
    def length(self) -> int:
        return 2 + len(self.payload)

    def to_bytes(self) -> bytes:
        body = bytes([self.length, self.channel, self.ident]) + self.payload
        return body + self.crc.to_bytes(2, "big")

    def hex(self) -> str:
        return self.to_bytes().hex(" ")


def build_frame(channel: int, ident: int, payload: bytes) -> Frame:
    """Build a frame with a correct CRC (for tests and for documentation)."""
    body = bytes([2 + len(payload), channel, ident]) + payload
    return Frame(channel, ident, payload, crc16(body), True)


def encode_bits(frame: Frame, preamble_units: int = 8) -> str:
    """The on-air bit string of a frame (for tests; nothing here transmits)."""
    return "0000" + PREAMBLE_UNIT * preamble_units + SYNC_BITS + manchester_encode(frame.to_bytes()) + "0000"


def find_frames(bits: str, min_preamble_bits: int = 24) -> List[Frame]:
    """Find frames in a demodulated bit string (normally one burst = one frame).

    A frame is the sync word preceded by a preamble that repeats with a period of
    8 bits, followed by Manchester coded bytes with a valid length byte.
    """
    frames: List[Frame] = []
    pos = 0
    while True:
        at = bits.find(SYNC_BITS, pos)
        if at < 0:
            break
        pos = at + 1
        if not _periodic_before(bits, at, min_preamble_bits):
            continue
        frame = parse_bytes(bits_to_bytes(manchester_decode(bits, at + 16)))
        if frame is not None:
            frames.append(frame)
            pos = at + 16
    return frames


def _periodic_before(bits: str, at: int, span: int, period: int = 8) -> bool:
    """True if the ``span`` bits before ``at`` repeat with ``period`` (the preamble)."""
    if at < span:
        return False
    chunk = bits[at - span : at]
    return all(chunk[i] == chunk[i + period] for i in range(span - period))


def parse_bytes(raw: bytes) -> Optional[Frame]:
    """Bytes -> Frame (``None`` if too short or the length byte does not fit)."""
    if len(raw) < 5:
        return None
    length = raw[0]
    total = 1 + length + 2
    if length < 2 or len(raw) < total:
        return None
    body = raw[: 1 + length]
    crc = int.from_bytes(raw[1 + length : total], "big")
    return Frame(
        channel=raw[1],
        ident=raw[2],
        payload=bytes(raw[3 : 1 + length]),
        crc=crc,
        crc_ok=crc16(body) == crc,
    )
