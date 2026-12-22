import json
import os
import unittest

from diesel_combo_rf import cc1101, framing, iq, messages, phy

HERE = os.path.dirname(__file__)
FIX = os.path.join(HERE, "fixtures")
EXPECTED = json.load(open(os.path.join(FIX, "expected.json")))


def decode_fixture(name):
    meta = EXPECTED[name]
    seg = iq.trim_to_signal(iq.read_cu8(os.path.join(FIX, name + ".cu8")))
    demod = phy.demodulate(seg, meta["rate"])
    return demod, framing.find_frames(demod.bits)


class Crc(unittest.TestCase):
    def test_known_frames(self):
        # frames recorded off the air
        for hexstr in (
            "0b 51 3a 00 00 00 00 00 00 00 00 00 48 28",
            "10 51 3a 0a 50 00 00 00 66 00 9a 00 f9 04 a2 00 91 88 ec",
        ):
            raw = bytes.fromhex(hexstr)
            self.assertEqual(framing.crc16(raw[:-2]), int.from_bytes(raw[-2:], "big"))


class Manchester(unittest.TestCase):
    def test_roundtrip(self):
        data = bytes(range(0, 256, 7))
        bits = framing.manchester_encode(data)
        self.assertEqual(framing.bits_to_bytes(framing.manchester_decode(bits)), data)

    def test_stops_at_invalid_pair(self):
        self.assertEqual(framing.manchester_decode("0110" + "11" + "0101"), "10")


class Framing(unittest.TestCase):
    def test_encode_then_find(self):
        frame = framing.build_frame(81, 58, bytes([1]) + bytes(8))
        found = framing.find_frames(framing.encode_bits(frame))
        self.assertEqual(len(found), 1)
        self.assertTrue(found[0].crc_ok)
        self.assertEqual(found[0].to_bytes(), frame.to_bytes())

    def test_bad_crc_is_flagged(self):
        frame = framing.build_frame(81, 58, bytes(9))
        bad = framing.Frame(frame.channel, frame.ident, frame.payload, frame.crc ^ 1, False)
        found = framing.find_frames(framing.encode_bits(bad))
        self.assertEqual(len(found), 1)
        self.assertFalse(found[0].crc_ok)

    def test_no_sync_no_frame(self):
        self.assertEqual(framing.find_frames("10" * 100), [])


class Fixtures(unittest.TestCase):
    """Real RTL-SDR captures (1.024 Msps, tuned 409.976 MHz), one burst each."""

    def test_every_fixture_decodes(self):
        for name, meta in EXPECTED.items():
            with self.subTest(name):
                demod, frames = decode_fixture(name)
                self.assertGreater(demod.coherence, 0.9)
                self.assertEqual([f.hex() for f in frames], meta["hex"])
                self.assertTrue(all(f.crc_ok for f in frames))

    def test_air_parameters(self):
        demod, _ = decode_fixture("status-a")
        # tones about -61 and +46 kHz from the tuned 409.976 MHz -> centre 409.970 MHz, +-53 kHz
        self.assertAlmostEqual(demod.low_hz / 1e3, -61.5, delta=3)
        self.assertAlmostEqual(demod.high_hz / 1e3, 46.5, delta=3)
        self.assertEqual(len(demod.bits), 391)

    def test_channel_and_id(self):
        _, frames = decode_fixture("cmd01")
        self.assertEqual((frames[0].channel, frames[0].ident), (81, 58))
        self.assertEqual(frames[0].payload[0], 0x01)


class Messages(unittest.TestCase):
    def test_status_fan_rpm(self):
        _, frames = decode_fixture("status-a")
        self.assertEqual(messages.kind(frames[0]), "status")
        st = messages.parse_status(frames[0])
        self.assertEqual((st.fan_rpm, st.pa, st.temperature_c, st.voltage_v), (2640, 102, 154, 11.86))
        _, frames = decode_fixture("status-b")
        st = messages.parse_status(frames[0])
        self.assertEqual((st.fan_rpm, st.voltage_v), (3780, 11.83))

    def test_command_codes(self):
        codes = [messages.command_code(decode_fixture(n)[1][0]) for n in ("cmd00", "cmd01", "cmd02")]
        self.assertEqual(codes, [0, 1, 2])


class Cc1101(unittest.TestCase):
    def test_registers_match_targets(self):
        r = cc1101.rx_config()
        self.assertAlmostEqual(cc1101.freq_from_regs(r["FREQ2"], r["FREQ1"], r["FREQ0"]), phy.CENTER_HZ, delta=1000)
        self.assertAlmostEqual(cc1101.drate_from_regs(r["MDMCFG4"] & 0x0F, r["MDMCFG3"]), phy.BAUD, delta=300)
        self.assertAlmostEqual(cc1101.chanbw_from_regs(r["MDMCFG4"] >> 6, (r["MDMCFG4"] >> 4) & 3), 203_000, delta=2000)
        self.assertAlmostEqual(cc1101.deviation_from_regs(r["DEVIATN"] >> 4, r["DEVIATN"] & 7), phy.DEVIATION_HZ, delta=3000)
        self.assertEqual((r["SYNC1"] << 8) | r["SYNC0"], framing.SYNC_WORD)


if __name__ == "__main__":
    unittest.main()
