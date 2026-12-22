"""CC1101 register values for receiving this link (computed, NOT yet tried on hardware).

Datasheet formulas, fXOSC = 26 MHz:
    f_carrier = fXOSC / 2^16 * FREQ
    R_DATA    = (256 + DRATE_M) * 2^DRATE_E / 2^28 * fXOSC
    BW_chan   = fXOSC / (8 * (4 + CHANBW_M) * 2^CHANBW_E)
    f_dev     = fXOSC / 2^17 * (8 + DEVIATION_M) * 2^DEVIATION_E

The sync word and the Manchester coding apply the way the CC1101 does them: the
preamble and sync word are sent plain, the packet bytes after the sync are Manchester
coded. The CRC of this protocol is not the CC1101's, so CC1101 CRC checking must be
off and the two CRC bytes read as data (use ``diesel_combo_rf.framing.crc16``).
"""

from __future__ import annotations

from typing import Dict, Tuple

from . import phy

F_XOSC = 26_000_000


def freq_regs(hz: float) -> Tuple[int, int, int]:
    value = round(hz * 65536 / F_XOSC)
    return (value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF


def freq_from_regs(freq2: int, freq1: int, freq0: int) -> float:
    return F_XOSC / 65536 * ((freq2 << 16) | (freq1 << 8) | freq0)


def drate_regs(baud: float) -> Tuple[int, int]:
    """(DRATE_E, DRATE_M) closest to ``baud``."""
    best = None
    for e in range(16):
        for m in range(256):
            rate = (256 + m) * (2**e) / 2**28 * F_XOSC
            err = abs(rate - baud)
            if best is None or err < best[0]:
                best = (err, e, m)
    return best[1], best[2]


def drate_from_regs(e: int, m: int) -> float:
    return (256 + m) * (2**e) / 2**28 * F_XOSC


def chanbw_regs(bw_hz: float) -> Tuple[int, int]:
    """(CHANBW_E, CHANBW_M) closest to ``bw_hz``."""
    best = None
    for e in range(4):
        for m in range(4):
            bw = F_XOSC / (8 * (4 + m) * 2**e)
            err = abs(bw - bw_hz)
            if best is None or err < best[0]:
                best = (err, e, m)
    return best[1], best[2]


def chanbw_from_regs(e: int, m: int) -> float:
    return F_XOSC / (8 * (4 + m) * 2**e)


def deviation_regs(dev_hz: float) -> Tuple[int, int]:
    """(DEVIATION_E, DEVIATION_M) closest to ``dev_hz``."""
    best = None
    for e in range(8):
        for m in range(8):
            dev = F_XOSC / 2**17 * (8 + m) * 2**e
            err = abs(dev - dev_hz)
            if best is None or err < best[0]:
                best = (err, e, m)
    return best[1], best[2]


def deviation_from_regs(e: int, m: int) -> float:
    return F_XOSC / 2**17 * (8 + m) * 2**e


def rx_config(
    centre_hz: float = phy.CENTER_HZ,
    baud: float = phy.BAUD,
    deviation_hz: float = phy.DEVIATION_HZ,
    rx_bandwidth_hz: float = 203_000,
) -> Dict[str, int]:
    """Register map for GFSK receive with sync 0x2DD4.

    Manchester stays OFF in the chip: the sync word is sent raw and only the bytes after it
    are Manchester coded, so the chip hands over the raw chips (2 per data bit, 38 bytes for
    the longest frame) and the host decodes them (see esphome/components/diesel_combo).
    """
    f2, f1, f0 = freq_regs(centre_hz)
    drate_e, drate_m = drate_regs(baud)
    bw_e, bw_m = chanbw_regs(rx_bandwidth_hz)
    dev_e, dev_m = deviation_regs(deviation_hz)
    mod_format_gfsk = 0b001
    manchester = 0
    sync_mode_16_of_16 = 0b010  # 16/16 sync bits (mode 3 = 30/32 would need the word sent twice)
    return {
        "FREQ2": f2,
        "FREQ1": f1,
        "FREQ0": f0,
        "MDMCFG4": (bw_e << 6) | (bw_m << 4) | drate_e,
        "MDMCFG3": drate_m,
        "MDMCFG2": (mod_format_gfsk << 4) | (manchester << 3) | sync_mode_16_of_16,
        "DEVIATN": (dev_e << 4) | dev_m,
        "SYNC1": SYNC1,
        "SYNC0": SYNC0,
        # fixed length 38 raw bytes = 19 Manchester-coded bytes (the longest frame seen);
        # packet CRC off, no address check
        "PKTCTRL1": 0x00,
        "PKTCTRL0": 0x00,
        "PKTLEN": 38,
    }


SYNC1, SYNC0 = 0x2D, 0xD4
