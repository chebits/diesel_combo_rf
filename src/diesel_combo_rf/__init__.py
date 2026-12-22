"""Decoder for the RF remote protocol of Chinese diesel combo (air/water) heaters."""

from .framing import Frame, build_frame, crc16, encode_bits, find_frames, parse_bytes
from .phy import BAUD, CENTER_HZ, DEVIATION_HZ, demodulate

__all__ = [
    "BAUD",
    "CENTER_HZ",
    "DEVIATION_HZ",
    "Frame",
    "build_frame",
    "crc16",
    "demodulate",
    "encode_bits",
    "find_frames",
    "parse_bytes",
]
