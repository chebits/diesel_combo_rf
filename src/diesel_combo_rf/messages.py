"""What is known about the payloads (see docs/PROTOCOL.md for the evidence)."""

from __future__ import annotations

from dataclasses import dataclass
from typing import Optional

from .framing import Frame

STATUS_LEN = 0x10  # frames sent every 1.5 s while the remote is awake
COMMAND_LEN = 0x0B  # frames seen around key presses


def kind(frame: Frame) -> str:
    """'status', 'command' or 'unknown' (by on-air length byte)."""
    if frame.length == STATUS_LEN:
        return "status"
    if frame.length == COMMAND_LEN:
        return "command"
    return "unknown"


@dataclass(frozen=True)
class Status:
    """Fields of the 1.5 s status frame. Offsets are into ``Frame.payload``
    (the bytes after len, channel and id). The first four were matched against the
    heater's own display on 2026-12-22 13:35 (2640 rpm, T 154 C, PA 102, 11.85 V)."""

    fan_rpm: int  # payload[0:2] big endian
    pa: int  # payload[5]; shown as "PA 102P" on the remote (meaning of PA not established)
    temperature_c: int  # payload[7]; "T 154C" on the remote
    voltage_v: float  # payload[10:12] big endian / 100; "V 11.85"
    raw: bytes  # whole payload; payload[9] (0xf9) and payload[13] (145/146) are not understood


def parse_status(frame: Frame) -> Optional[Status]:
    if kind(frame) != "status" or len(frame.payload) < 14:
        return None
    p = frame.payload
    return Status(
        fan_rpm=int.from_bytes(p[0:2], "big"),
        pa=p[5],
        temperature_c=p[7],
        voltage_v=int.from_bytes(p[10:12], "big") / 100,
        raw=p,
    )


def command_code(frame: Frame) -> Optional[int]:
    """The byte after the id in the weaker frames (00 / 01 / 02 seen)."""
    if kind(frame) != "command" or not frame.payload:
        return None
    return frame.payload[0]
