"""Physical layer of the diesel combo heater remote link.

Measured on 2026-12-22 with an RTL-SDR (see docs/PROTOCOL.md): constant-envelope
2-GFSK at 50 kbaud, tones about +-53 kHz around ~409.970 MHz.
"""

from __future__ import annotations

import cmath
import math
from dataclasses import dataclass
from typing import List, Sequence

CENTER_HZ = 409_970_000
BAUD = 50_000
DEVIATION_HZ = 53_000  # tone offset from the centre, measured (not a datasheet value)


def fm_demod(iq: Sequence[complex], rate: float, step: int = 2) -> List[float]:
    """Instantaneous frequency in Hz, one value per ``step`` samples.

    Uses the phase of the sum of ``x[n] * conj(x[n-1])`` over each step, which is
    robust to the heavy amplitude noise of 8-bit captures.
    """
    out: List[float] = []
    scale = rate / (2 * math.pi)
    for i in range(step, len(iq), step):
        acc = 0j
        for n in range(i - step + 1, i + 1):
            acc += iq[n] * iq[n - 1].conjugate()
        out.append(math.atan2(acc.imag, acc.real) * scale)
    return out


@dataclass(frozen=True)
class Demod:
    bits: str  # '1' = upper tone
    centre_hz: float  # offset of the tone midpoint from the capture centre
    low_hz: float
    high_hz: float
    coherence: float  # 0..1, how well the edges line up with the symbol clock


def _percentile(sorted_values: Sequence[float], q: float) -> float:
    return sorted_values[min(len(sorted_values) - 1, int(q * len(sorted_values)))]


def slice_bits(freq: Sequence[float], values_per_second: float, baud: float = BAUD) -> Demod:
    """Recover bits from an instantaneous-frequency trace.

    Symbol timing comes from the phase of the edges modulo one symbol (a circular
    mean), so no preamble knowledge is needed; each bit is the trace sampled in the
    middle of its symbol, compared with the midpoint of the two tones.
    """
    if len(freq) < 8:
        raise ValueError("trace too short")
    ordered = sorted(freq)
    low = _percentile(ordered, 0.10)
    high = _percentile(ordered, 0.90)
    mid = (low + high) / 2
    state = [v > mid for v in freq]
    edges = [i / values_per_second for i in range(1, len(state)) if state[i] != state[i - 1]]
    if not edges:
        raise ValueError("no transitions found")
    z = sum(cmath.exp(2j * math.pi * t * baud) for t in edges) / len(edges)
    coherence = abs(z)
    # Edges sit at symbol boundaries; the symbol centre is half a symbol later.
    boundary = (cmath.phase(z) / (2 * math.pi)) / baud
    period = 1.0 / baud
    duration = len(freq) / values_per_second
    first = boundary + period / 2
    while first - period > 0:
        first -= period
    bits = []
    t = first
    while t < duration:
        idx = int(t * values_per_second)
        if idx >= len(freq):
            break
        bits.append("1" if freq[idx] > mid else "0")
        t += period
    return Demod("".join(bits), mid, low, high, coherence)


def demodulate(iq: Sequence[complex], rate: float, baud: float = BAUD) -> Demod:
    """Samples of one burst (centred on the signal) -> bits."""
    step = 2
    freq = fm_demod(iq, rate, step)
    return slice_bits(freq, rate / step, baud)
