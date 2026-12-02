"""Host tests for src/media/eq.c: the fixed-point parametric EQ must match the float design.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_eq.py
"""
import random
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import make_eq_tables as design  # noqa: E402

TOOL = ROOT / "build" / "eq_tool.exe"
FLAT = [(2, 0, 1), (5, 0, 2), (8, 0, 2), (11, 0, 2), (14, 0, 2), (17, 0, 2), (20, 0, 2),
        (23, 0, 2), (26, 0, 2), (29, 0, 1)]


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O2", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "eq_tool.c"),
                    str(ROOT / "src" / "media" / "eq.c"),
                    str(ROOT / "src" / "media" / "eq_tables.c")], check=True)


def expected_db(bands, rate, frequency, preamp=0):
    sections = [design.biquad(design.KINDS[i], design.FREQUENCIES[f], g, design.Q_TENTHS[q] / 10, rate)
                for i, (f, g, q) in enumerate(bands)
                if g != 0 and design.FREQUENCIES[f] * 2 < rate]
    positive = sorted((g for _, g, _ in bands if g > 0), reverse=True)
    headroom = positive[0] + (sum(positive[1:]) + 1) // 2 if positive else 0
    headroom = max(headroom, 3) if sections else headroom
    return design.response_db(sections, frequency, rate) - min(headroom - preamp, 36)


class EqTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()

    def run_eq(self, bands, rate, bits, frequency, amplitude=0.1, chunk=4096, on=1, preamp=0):
        flat = [str(value) for band in bands for value in band]
        result = subprocess.run([str(TOOL), str(on), str(rate), str(bits), str(frequency),
                                 str(amplitude), str(chunk), *flat, str(preamp)],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        first, second = result.stdout.split("\n")[:2]
        gain, extreme, mirrored, identical = first.split()
        return float(gain), int(extreme), mirrored == "1", identical == "1", int(second)

    def test_off_or_flat_passes_samples_through_untouched(self):
        boosted = [(7, 6, 1)] + FLAT[1:]
        self.assertTrue(self.run_eq(boosted, 44100, 24, 1000, on=0)[3])
        self.assertTrue(self.run_eq(FLAT, 96000, 24, 1000)[3])

    def test_each_band_type_matches_its_design_at_every_rate(self):
        cases = [[(7, 6, 1)] + FLAT[1:], [(7, -9, 3)] + FLAT[1:],
                 FLAT[:2] + [(17, 12, 4)] + FLAT[3:], FLAT[:6] + [(19, -12, 0)] + FLAT[7:],
                 FLAT[:9] + [(26, 8, 1)], FLAT[:9] + [(27, -6, 2)]]
        for bands in cases:
            for rate in design.RATES:
                for frequency in (60, 150, 1000, 2500, 8000, 14000):
                    with self.subTest(bands=bands, rate=rate, frequency=frequency):
                        gain = self.run_eq(bands, rate, 24, frequency)[0]
                        self.assertAlmostEqual(gain, expected_db(bands, rate, frequency), delta=0.15)

    def test_random_five_band_curves_match_the_design(self):
        generator = random.Random(3)
        for _ in range(25):
            bands = [(generator.randrange(4, 31), generator.randrange(-12, 13),
                      generator.randrange(7)) for _ in range(10)]
            rate = generator.choice(design.RATES)
            frequency = generator.choice((50, 200, 700, 3000, 9000, 15000))
            with self.subTest(bands=bands, rate=rate, frequency=frequency):
                gain = self.run_eq(bands, rate, 24, frequency, amplitude=0.05)[0]
                self.assertAlmostEqual(gain, expected_db(bands, rate, frequency), delta=0.25)

    def test_lowest_frequencies_stay_stable_at_the_highest_rate(self):
        for index in (0, 1, 2, 3):
            bands = [(index, 12, 2)] + FLAT[1:]
            with self.subTest(frequency=design.FREQUENCIES[index]):
                gain = self.run_eq(bands, 192000, 24, 1000)[0]
                self.assertAlmostEqual(gain, expected_db(bands, 192000, 1000), delta=0.3)
                low = self.run_eq(bands, 192000, 24, design.FREQUENCIES[index])[0]
                self.assertAlmostEqual(low, expected_db(bands, 192000, design.FREQUENCIES[index]),
                                       delta=1.0)

    def test_16_bit_files_get_the_same_response(self):
        bands = [(7, 6, 1)] + FLAT[1:]
        self.assertAlmostEqual(self.run_eq(bands, 44100, 16, 60)[0],
                               expected_db(bands, 44100, 60), delta=0.2)

    def test_full_scale_input_never_exceeds_the_sample_range(self):
        loud = [(f, 12, q) for f, _, q in FLAT]
        for bits in (16, 24):
            with self.subTest(bits=bits):
                extreme = self.run_eq(loud, 44100, bits, 400, amplitude=1.0)[1]
                self.assertLessEqual(extreme, 2 ** (bits - 1))

    def test_both_channels_keep_their_own_filter_state(self):
        self.assertTrue(self.run_eq([(7, 5, 1)] + FLAT[1:], 48000, 24, 300)[2])

    def test_block_size_does_not_change_the_output(self):
        bands = [(7, 5, 1), (13, -4, 3), (17, 3, 2), (23, -6, 5)] + FLAT[4:9] + [(27, 4, 1)]
        whole = self.run_eq(bands, 44100, 24, 440, chunk=1 << 17)[4]
        for chunk in (1, 7, 1152, 4096):
            with self.subTest(chunk=chunk):
                self.assertEqual(self.run_eq(bands, 44100, 24, 440, chunk=chunk)[4], whole)

    def test_any_active_band_lowers_the_level_by_at_least_3_db(self):
        small_cut = FLAT[:5] + [(17, -2, 2)] + FLAT[6:]
        self.assertAlmostEqual(self.run_eq(small_cut, 44100, 24, 100)[0], -3.0, delta=0.15)

    def test_preamp_lowers_the_level_by_its_value(self):
        self.assertAlmostEqual(self.run_eq(FLAT, 44100, 24, 1000, preamp=-6)[0], -6.0, delta=0.1)
        boosted = [(7, 6, 1)] + FLAT[1:]
        self.assertAlmostEqual(self.run_eq(boosted, 44100, 24, 1000, preamp=-4)[0],
                               expected_db(boosted, 44100, 1000, -4), delta=0.15)

    def test_unknown_rate_or_out_of_range_settings_are_safe(self):
        boosted = [(7, 6, 1)] + FLAT[1:]
        self.assertTrue(self.run_eq(boosted, 32000, 16, 100)[3])
        broken = [(200, 6, 1), (13, 90, 2), (17, 3, 99)] + FLAT[3:]
        self.assertTrue(self.run_eq(broken, 44100, 16, 100)[3])


if __name__ == "__main__":
    unittest.main()
