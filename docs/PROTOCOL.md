# Protocol notes

Measured 2026-12-22 with an RTL-SDR (E4000 tuner) on the heater's boat, then confirmed by
transmitting from a T-Deck (SX1262) and receiving the heater's answers on the same radio.
44 of 44 frames in the first capture decode with a valid CRC.

## Summary of what is established

* The carrier is **fixed at 409.97 MHz**. The `channel` byte is only an address inside the frame; a
  heater set to channel 177 still talks on 409.97 MHz. Channel and `id` just have to match.
* The heater **does not transmit on its own**. It answers a poll (a type A frame with code 0), and then
  broadcasts its status every 1.5 s for as long as it keeps being polled (the remote does this while awake).
* Anything that can send a correct type A frame can control it. A **T-Deck at -3 dBm, 1 m away** does.
* Transmit at the lowest power that works: 406.1-410 MHz is federal spectrum in the US (the heater is a
  China-market part; 409.75-409.99 MHz is a licence-free 0.5 W band there).

## Physical layer (measured)

* Constant envelope, so FSK. Tones at about 409.917 and 410.023 MHz (-61 / +46 kHz from the
  409.976 MHz the receiver was tuned to): centre ~409.970 MHz, deviation ~53 kHz.
* Symbol period 20 us (edge coherence 0.98 on every strong burst) = 50 kbaud.
* Frames: strong 7.83 ms (391 bits) and weaker 6.23 ms (311 bits).

## Bits on the air

```
0000  (0x2D x 8, shifted)  0010110111010100  <Manchester coded frame bytes>  0000
      preamble             sync 0x2DD4
```

The Manchester part starts right after the 16 sync bits and runs until the first invalid
pair. Convention that makes the CRC work: pair `01` = 1, `10` = 0, bytes MSB first.

## Frame

`len | channel | id | payload | crc_hi | crc_lo`, `len` = number of bytes after itself not
counting the two CRC bytes (11 and 16 seen). `channel` 0x51 = 81 and `id` 0x3a = 58 are
the values shown on the controller of the measured unit (they were read off its screen).
CRC-16: poly 0x1021, init 0x2345, no reflection, xorout 0, big endian, covering `len`
through the last payload byte. (Found by showing that the CRC residue was constant per
length for 7 distinct frames, then solving for the initial value.)

## Frame types seen

**Type A, `len = 0x0b` (weaker, ~6.2 ms):** `0b 51 3a CC 00 00 00 00 00 00 00 00 crc`

* `CC = 00` repeated around key presses, `01` and `02` in other frames.
* Which key is which is not established: the capture's press labels are too rough
  (the person pressing reacted to audio cues 1-3 s late).
* Always followed 126 ms later by a type B frame.

**Type B, `len = 0x10` (stronger, ~7.8 ms), every 1.500 s while the remote is awake.**
Payload (bytes after len/channel/id, 14 bytes): `rr rr 00 00 00 pa 00 tt 00 f9 vv vv 00 xx`

| payload | field | evidence |
|---|---|---|
| 0-1 (u16 BE) | fan speed, rpm | operator read "2640 rpm" off the heater, live frames carried `0a 50` = 2640; the value moved with key presses (2640, 2760, 2820, 3780 transient, 2880) |
| 5 | "PA", 102 (0x66) | operator read "PA 102P" on the remote |
| 7 | temperature, 154 C (0x9a) | operator read "T is 154C" |
| 10-11 (u16 BE) / 100 | supply voltage, 11.85 V (`04 a1`) | operator read "V 11.85"; the low byte wobbled 139-163 within seconds, i.e. 11.63-11.87 V |
| 9 | 0xf9 = 249 | constant, unknown |
| 13 | 145 / 146 | toggles, unknown |

The operator also reported the heater in **gear 1** at 2640 rpm, so gear 1 = 2640 rpm; the
other gears are not mapped yet.

Which side sends which frame is an inference from amplitude and timing only (the strong
frames are periodic and carry slowly changing values, so they look like controller
status; the weaker ones appear only around key presses, so they look like remote
commands). It is not proven.

## Not known

* The run-state, start/shutdown and fault codes (status payload bytes 9 and 13, and what the temperature
  field does while starting and cooling, have not been mapped).
* What the water key's two frames mean (see below), and whether the gear keys can be driven past 4 reliably
  (gears 5-7 were seen only in short tests).
* There is **no pairing**: nothing is exchanged. Matching channel and id is all it takes.
* The CC1101 route: a common 433 MHz CC1101 board neither receives nor transmits usefully at 410 MHz.
  `python -m diesel_combo_rf cc1101` prints register values for a board that could.

## How it was found

An RTL-SDR streamed IQ over TCP; burst envelopes gave the 1.5 s cadence, the instantaneous
frequency gave FSK and the symbol period, runs of `1010...` in the bit stream showed the
Manchester coding, and the leftover CRC solved as above.


## Command codes = target gear (observed 2026-12-22 13:39-13:41)

The remote's weaker frame carries the **target gear** in its first payload byte
(00 = idle poll, 01..07 seen). The operator stepped 2 -> 7 and back to 1; the codes
came out 03, 04, 05, 06, 07, 06, 02, 01 and the fan followed with a lag of a few seconds.

| gear | steady fan rpm | note |
|---|---|---|
| 1 | 2640 | confirmed (also the settle point after stepping back down) |
| 2 | 2880 | |
| 3 | 3180 | |
| 4 | 3480 | |
| 5-7 | not settled | next press arrived first; fan reached 4560 rpm while heading to gear 7 |

The fan ramps ~60-120 rpm/s and falls faster (4560 -> 2640 in 8 s). Temperature (payload 7)
is live but slow: 154 -> 156 C over ~1 min at high rpm. PA (payload 5) stayed 102 throughout.
Voltage sags from ~11.85 V to ~11.3 V at high rpm. The remote stops sending keys/status
about 20 s after the last activity (monitor reported QUIET at 13:41:37).

## Remote key frames (type A payload, observed 2026-12-22 15:35-15:46)

Payload = bytes after `len channel id`; only the first three matter, the rest are 0.

| key | p0 | p1 | p2 | status |
|---|---|---|---|---|
| idle poll | 00 | 00 | 00 | confirmed: wakes the heater |
| gear N (1-7) | N | 00 | 00 | confirmed (gear 2 -> 2880 rpm) |
| power on | 00 | 01 | 00 | confirmed: the heater started a few seconds later |
| power off | 00 | 02 | 02 | confirmed by the operator pressing the same key while it ran |
| water key, press A | 00 | 01 | 01 | **unlabeled**: it alternates with press B |
| water key, press B | 00 | 00 | 02 | **unlabeled** |

A press is sent as 5-6 copies about 0.3 s apart. The power key alternates on/off the same way the water
key alternates its two frames; whether p1/p2 are a (target, opcode) pair or two separate fields is not
settled by this data (power on and the water key's first frame share (p0, p1) but not p2).

Heater behaviour on power-on (T 46 C, 12.05 V): fan 0 -> 360 -> 1440 -> ~1700 rpm in about 6 s then
~1650 rpm; supply voltage sags to about 9.7 V while the glow plug heats.

## Control from Home Assistant

`esphome/tdeck/` implements this: it polls with a type A idle frame every 3 s (the "Heater Polling"
switch turns that off), reads type B frames, and sends type A frames for gear, power and the water key.
Frames are sent at -3 dBm, 2 repeats for gear, 6 for power and the water key.
