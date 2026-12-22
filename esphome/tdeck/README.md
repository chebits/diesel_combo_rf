# T-Deck heater bridge

ESPHome firmware for a LilyGO T-Deck (SX1262) that talks to the diesel combo heater on 409.97 MHz:
polls it every 3 s (it is silent until polled), decodes its status frames on the radio, and exposes
fan rpm, temperature, voltage, link, gear select, power switch and a water-key toggle to Home Assistant.

- Put the T-Deck within a metre or two of the heater (TX is -3 dBm by default).
- Copy `secrets.yaml.example` to `secrets.yaml` and fill in your WiFi.
- Set `heater_channel` / `heater_id` in the substitutions, or change them live from HA ("Heater Channel", "Heater ID").
- Power on `00 01 00`, power off `00 02 02` (verified). The water-key button alternates `00 01 01` / `00 00 02` and is untested: which is on and which is off is unknown.
- This is a plain ESPHome config plus an `includes:` header (`sx.h`: the SX1262 driver and the heater code), not yet a packaged `external_components` module.
- This transmits on 409.97 MHz, which is licensed spectrum in the US (federal band). Know your local rules; keep it minimal.

## Gear thermostat (on the device)

"Heater Thermostat" (off by default) steps the gear +/-1 every step interval while the heater runs: up when the
followed sensor is below target - band, down when above target + band, within min..max gear. It never switches the
heater on or off. The target, band, step interval, gear limits and the followed sensor (type its entity id into
"Heater Thermostat Sensor") are entities on the device and survive reboots. "Heater Thermostat Reading" shows what it sees.
It works from the Heater Gear select (what was last sent); a gear set on the remote is not seen. Untested against a cold cabin.
