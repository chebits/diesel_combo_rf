# diesel_combo_rf

Chinese diesel **combo air/water heater** (the 7 kW unit sold as "GR-D8", with an LCD
controller and a small RF remote): its remote protocol, worked out from RTL-SDR
captures, plus a dependency-free Python decoder.

Status: **receive side only.** The physical layer, framing, Manchester coding and CRC are
decoded and tested against real captures. What most payload bytes *mean* is still open
(see [docs/PROTOCOL.md](docs/PROTOCOL.md)). Nothing in this repo transmits.

## On the air

| | |
|---|---|
| carrier | about 409.970 MHz |
| modulation | 2-GFSK, tones about +-53 kHz, **50 kbaud** |
| sync word | `0x2DD4` after a `0x2D` preamble |
| bytes | Manchester coded (`01` = 1, `10` = 0), MSB first |
| frame | `len \| channel \| id \| payload \| crc16` |
| crc | CRC-16, poly `0x1021`, init `0x2345`, no reflection, over `len..payload` |

Seen so far (channel 81, id 58 on the unit it was measured on):

* an 11-byte-payload frame carrying a command byte (`00` poll, `01`, `02` seen when keys were pressed);
* a 16-byte frame sent every 1.500 s while the remote is awake, with slowly changing values.

## Use

```sh
pip install -e .
# an rtl_sdr capture: rtl_sdr -f 409976000 -s 1024000 -g 40 capture.cu8
python -m diesel_combo_rf decode capture.cu8 --rate 1024000
python -m diesel_combo_rf cc1101        # CC1101 receive registers (computed, untested)
```

```python
from diesel_combo_rf import iq, phy, framing

for burst in iq.find_bursts("capture.cu8", 1_024_000):
    samples = iq.trim_to_signal(iq.read_cu8("capture.cu8", burst.start, burst.end - burst.start))
    for frame in framing.find_frames(phy.demodulate(samples, 1_024_000).bits):
        print(frame.channel, frame.ident, frame.payload.hex(), frame.crc_ok)
```

Tests: `PYTHONPATH=src python3 -m unittest discover -s tests`

Capture tips: tune a few tens of kHz from 409.97 MHz, use a **low gain** (the burst is strong
when the remote is near; clipped captures cannot be demodulated), 1.024 Msps is enough.
