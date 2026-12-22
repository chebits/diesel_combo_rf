# Protocol notes

Measured 2026-12-22 with an RTL-SDR (E4000 tuner) on the heater's boat; frames recorded
while the remote was awake and while UP/DOWN were pressed. 44 of 44 frames in the
capture decode with a valid CRC.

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

* Meaning of every payload byte, key codes, whether there are frames for power on/off,
  mode (air / water) and fan or pump level.
* Why the 1.5 s frames stop when the remote sleeps (keep-alive, or a reply to something).
* Pairing: how the channel/id are exchanged.
* The exact CC1101 settings (`python -m diesel_combo_rf cc1101` prints computed values that have
  not been tried on hardware).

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
