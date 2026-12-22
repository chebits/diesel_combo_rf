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
