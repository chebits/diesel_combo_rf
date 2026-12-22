"""Find every burst in a cu8 capture and print its demodulated bits.

    PYTHONPATH=src python3 tools/survey.py capture.cu8 --rate 1024000 [--max 200]
"""
import argparse

from diesel_combo_rf import iq, phy

ap = argparse.ArgumentParser()
ap.add_argument("path")
ap.add_argument("--rate", type=float, required=True)
ap.add_argument("--max", type=int, default=1000)
ap.add_argument("--bits", action="store_true", help="print the bits")
a = ap.parse_args()

for b in iq.find_bursts(a.path, a.rate)[: a.max]:
    seg = iq.trim_to_signal(iq.read_cu8(a.path, max(0, b.start - 512), b.end - b.start + 1024))
    d = phy.demodulate(seg, a.rate)
    amp = sorted(abs(s) for s in seg)[len(seg) // 2]
    print(f"t={b.start_s:8.3f}s len={len(seg)/a.rate*1e3:5.2f}ms amp={amp:.2f} bits={len(d.bits):3d} "
          f"coh={d.coherence:.2f} lo={d.low_hz/1e3:6.1f} hi={d.high_hz/1e3:6.1f}kHz")
    if a.bits:
        print("   ", d.bits)
