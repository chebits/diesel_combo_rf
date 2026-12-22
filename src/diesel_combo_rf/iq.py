"""Raw capture helpers: ``cu8`` files (interleaved unsigned 8-bit I/Q, as written by
``rtl_sdr`` or read from ``rtl_tcp``) and a simple burst finder."""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Iterator, List, Optional

Sample = complex


def cu8_to_complex(data: bytes) -> List[Sample]:
    """Convert interleaved unsigned 8-bit I/Q bytes to complex samples in [-1, 1]."""
    return [
        complex((data[i] - 127.5) / 127.5, (data[i + 1] - 127.5) / 127.5)
        for i in range(0, len(data) - 1, 2)
    ]


def read_cu8(path: str, start: int = 0, count: Optional[int] = None) -> List[Sample]:
    """Read ``count`` complex samples starting at sample index ``start``."""
    with open(path, "rb") as f:
        f.seek(start * 2)
        data = f.read(-1 if count is None else count * 2)
    return cu8_to_complex(data)


@dataclass(frozen=True)
class Burst:
    """A stretch of strong signal, in sample indexes (``end`` is exclusive)."""

    start: int
    end: int
    rate: float

    @property
    def start_s(self) -> float:
        return self.start / self.rate

    @property
    def duration_s(self) -> float:
        return (self.end - self.start) / self.rate


def _strided_magnitudes(path: str, stride: int, chunk: int = 1 << 20) -> Iterator[float]:
    """Yield |sample| for every ``stride``-th sample of the file, streaming."""
    with open(path, "rb") as f:
        index = 0
        while True:
            data = f.read(chunk * 2)
            if not data:
                return
            n = len(data) // 2
            # Align the stride grid across chunks.
            first = (-index) % stride
            for i in range(first, n, stride):
                re = (data[2 * i] - 127.5) / 127.5
                im = (data[2 * i + 1] - 127.5) / 127.5
                yield math.hypot(re, im)
            index += n


def noise_floor(path: str, stride: int = 257) -> float:
    """Median magnitude of the capture; with sparse bursts this is the noise floor."""
    mags = sorted(_strided_magnitudes(path, stride))
    if not mags:
        raise ValueError("empty capture")
    return mags[len(mags) // 2]


def find_bursts(
    path: str,
    rate: float,
    *,
    threshold: Optional[float] = None,
    stride: int = 16,
    merge_gap_s: float = 0.0004,
    min_len_s: float = 0.002,
) -> List[Burst]:
    """Find bursts of signal.

    ``threshold`` is a linear magnitude; by default it is 8x the noise floor
    (about 18 dB over it). Edges are accurate to ``stride`` samples.
    """
    if threshold is None:
        threshold = max(8.0 * noise_floor(path), 0.03)
    bursts: List[Burst] = []
    cur_start: Optional[int] = None
    last_hot = 0
    gap = int(merge_gap_s * rate)
    for k, mag in enumerate(_strided_magnitudes(path, stride)):
        i = k * stride
        if mag > threshold:
            if cur_start is None:
                cur_start = i
            last_hot = i
        elif cur_start is not None and i - last_hot > gap:
            if (last_hot - cur_start) / rate >= min_len_s:
                bursts.append(Burst(cur_start, last_hot + stride, rate))
            cur_start = None
    if cur_start is not None and (last_hot - cur_start) / rate >= min_len_s:
        bursts.append(Burst(cur_start, last_hot + stride, rate))
    return bursts


def trim_to_signal(iq: List[Sample], fraction: float = 0.4) -> List[Sample]:
    """Cut the quiet lead-in/out: keep from the first to the last sample whose
    magnitude exceeds ``fraction`` of the burst's median magnitude."""
    if not iq:
        return iq
    mags = [abs(s) for s in iq]
    level = fraction * sorted(mags)[len(mags) // 2 + len(mags) // 4 if len(mags) > 4 else 0]
    first = next((i for i, m in enumerate(mags) if m > level), 0)
    last = len(mags) - next((i for i, m in enumerate(reversed(mags)) if m > level), 0)
    return iq[first:last]
