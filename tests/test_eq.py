"""Host tests for src/media/eq.c: the fixed-point EQ must match the designed frequency response.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_eq.py
"""
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import make_eq_tables as design  # noqa: E402

TOOL = ROOT / "build" / "eq_tool.exe"


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O2", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "eq_tool.c"),
                    str(ROOT / "src" / "media" / "eq.c"),
                    str(ROOT / "src" / "media" / "eq_tables.c")], check=True)


def expected_db(preset, rate, frequency):
    bands = design.PRESETS[preset][1]
    if not bands:
        return 0.0
    sections = [design.biquad(*band, rate) for band in bands]
    headroom = max(0.0, design.peak_gain_db(bands, rate))
    return design.response_db(sections, frequency, rate) - headroom


class EqTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()

    def run_eq(self, preset, rate, bits, frequency, amplitude=0.25, chunk=4096):
        result = subprocess.run([str(TOOL), str(preset), str(rate), str(bits), str(frequency),
                                 str(amplitude), str(chunk)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        first, second = result.stdout.split("\n")[:2]
        gain, extreme, mirrored, identical = first.split()
        return float(gain), int(extreme), mirrored == "1", identical == "1", int(second)

    def test_off_passes_samples_through_untouched(self):
        for rate in (44100, 96000):
            self.assertTrue(self.run_eq(0, rate, 24, 1000)[3])

    def test_every_preset_matches_its_design_at_every_rate(self):
        for preset in range(1, len(design.PRESETS)):
            for rate in design.RATES:
                for frequency in (60, 150, 1000, 2500, 8000, 14000):
                    with self.subTest(preset=preset, rate=rate, frequency=frequency):
                        gain = self.run_eq(preset, rate, 24, frequency)[0]
                        self.assertAlmostEqual(gain, expected_db(preset, rate, frequency), delta=0.1)

    def test_16_bit_files_get_the_same_response(self):
        gain = self.run_eq(1, 44100, 16, 60)[0]
        self.assertAlmostEqual(gain, expected_db(1, 44100, 60), delta=0.15)

    def test_full_scale_input_never_exceeds_the_sample_range(self):
        for preset in range(1, len(design.PRESETS)):
            for bits in (16, 24):
                with self.subTest(preset=preset, bits=bits):
                    extreme = self.run_eq(preset, 44100, bits, 90, amplitude=1.0)[1]
                    self.assertLessEqual(extreme, 2 ** (bits - 1))

    def test_both_channels_keep_their_own_filter_state(self):
        self.assertTrue(self.run_eq(4, 48000, 24, 300)[2])

    def test_block_size_does_not_change_the_output(self):
        whole = self.run_eq(4, 44100, 24, 440, chunk=1 << 17)[4]
        for chunk in (1, 7, 1152, 4096):
            with self.subTest(chunk=chunk):
                self.assertEqual(self.run_eq(4, 44100, 24, 440, chunk=chunk)[4], whole)

    def test_unknown_rate_or_preset_leaves_audio_untouched(self):
        self.assertTrue(self.run_eq(1, 32000, 16, 100)[3])
        self.assertTrue(self.run_eq(9, 44100, 16, 100)[3])


if __name__ == "__main__":
    unittest.main()
