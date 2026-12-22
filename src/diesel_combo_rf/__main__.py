"""``python -m diesel_combo_rf decode capture.cu8 --rate 1024000 --centre 409976000``"""

import argparse
import sys

from . import framing, iq, phy


def decode_capture(path: str, rate: float, centre_hz: float, *, offset_hz: float = None) -> int:
    """Print every frame found in a cu8 capture. Returns the number of valid frames."""
    # The capture is assumed to be tuned within a few tens of kHz of the signal;
    # the FM demodulator is insensitive to a constant offset.
    good = 0
    for burst in iq.find_bursts(path, rate):
        seg = iq.trim_to_signal(iq.read_cu8(path, max(0, burst.start - 512), burst.end - burst.start + 1024))
        try:
            demod = phy.demodulate(seg, rate)
        except ValueError:
            continue
        if demod.coherence < 0.8:
            continue
        for frame in framing.find_frames(demod.bits):
            good += frame.crc_ok
            print(f"{burst.start_s:9.3f}s  {'ok ' if frame.crc_ok else 'BAD'}  ch={frame.channel} id={frame.ident}  {frame.hex()}")
    return good


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="diesel_combo_rf")
    sub = ap.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("decode", help="decode frames from an rtl_sdr .cu8 capture")
    d.add_argument("path")
    d.add_argument("--rate", type=float, required=True, help="sample rate in Hz")
    d.add_argument("--centre", type=float, default=phy.CENTER_HZ, help="tuned frequency in Hz (informational)")
    c = sub.add_parser("cc1101", help="print CC1101 receive registers")
    args = ap.parse_args(argv)
    if args.cmd == "decode":
        decode_capture(args.path, args.rate, args.centre)
        return 0
    from . import cc1101

    for name, value in cc1101.rx_config().items():
        print(f"{name:8s} 0x{value:02X}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
