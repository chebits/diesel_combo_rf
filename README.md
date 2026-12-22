# diesel_combo_rf

Chinese diesel **combo air/water heater** (the 7 kW unit sold as "GR-D8", with an LCD
controller and a small RF remote): its remote protocol, worked out from RTL-SDR
captures, plus a dependency-free Python decoder.

Status: **it works end to end.** The protocol is decoded (physical layer, framing, Manchester
coding, CRC, the status frame and the remote's key codes) and tested against real captures, and
an **ESPHome firmware for a LilyGO T-Deck (SX1262)** polls the heater, decodes its replies and
controls it from Home Assistant: fan speed, temperature and voltage readouts, gear 1-7, power on/off,
and the remote's water key. Still open: the heater's run-state and fault bytes, and what the water key's
two frames mean (see [docs/PROTOCOL.md](docs/PROTOCOL.md)).

**Heads-up:** this transmits at 409.97 MHz. That is a licence-free band in China, but federal
spectrum in the US (406.1-410 MHz). Use it at very low power, short range, and know your local rules.

## What is in here

| | |
|---|---|
| `esphome/tdeck/` | **the working bridge**: ESPHome firmware for a T-Deck (see its README). Polls every 3 s, decodes status frames on the radio, exposes sensors, a gear select, a power switch, a water-key button, and channel / id numbers |
| `src/diesel_combo_rf/` | Python decoder (IQ -> bits -> frames -> fields) and a live reader for an `rtl_tcp` stream |
| `tools/` | `monitor.py` (prints key presses and status changes from an SDR), `sdr_bridge.py` (SDR -> MQTT discovery; read-only, only sees frames while the heater is being polled) |
| `esphome/components/diesel_combo/` | an ESPHome component for a **CC1101**. Kept for reference, but a common 433 MHz CC1101 board is deaf at 410 MHz, so it does not work on that hardware |

## On the air

| | |
|---|---|
| carrier | about 409.970 MHz |
| modulation | 2-GFSK, tones about +-53 kHz, **50 kbaud** |
| sync word | `0x2DD4` after a `0x2D` preamble |
| bytes | Manchester coded (`01` = 1, `10` = 0), MSB first |
| frame | `len \| channel \| id \| payload \| crc16` |
| crc | CRC-16, poly `0x1021`, init `0x2345`, no reflection, over `len..payload` |

The carrier is fixed at 409.97 MHz; the **channel is only an address inside the frame** (it does not
move the frequency). Channel and id just have to match between the remote, whatever polls, and the heater
(the remote's is 81 and hard-coded; the heater's channel is a setting; the measured unit uses id 58).

* **type A** (11-byte payload, from the remote or any poller): `00 00 00` idle poll, `<gear> 00 00` set gear, `00 01 00` power on, `00 02 02` power off, `00 01 01` / `00 00 02` the water key (meaning untested);
* **type B** (16 bytes, from the heater): fan rpm, temperature, voltage, ... every 1.5 s. **The heater is silent until it is polled**, then it answers and keeps broadcasting for as long as the polls keep coming.

## Use

```sh
pip install -e .
# an rtl_sdr capture: rtl_sdr -f 409976000 -s 1024000 -g 40 capture.cu8
python -m diesel_combo_rf decode capture.cu8 --rate 1024000
python -m diesel_combo_rf cc1101        # CC1101 register values for the (unused) CC1101 component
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

## License

MIT, see [LICENSE](LICENSE). The radio side is your responsibility: check your local rules for 409.97 MHz before transmitting.
