"""Host tests for src/media/flac.c: decode FLAC files made by libFLAC (via soundfile) and
compare every sample.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_flac.py
"""
import io
import random
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
import soundfile

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build" / "flac_tool.exe"


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "flac_tool.c"),
                    str(ROOT / "src" / "media" / "flac.c")], check=True)


def music(seconds, rate, channels, seed=1, correlated=True):
    generator = np.random.default_rng(seed)
    t = np.arange(int(seconds * rate)) / rate
    base = (0.5 * np.sin(2 * np.pi * 440 * t) + 0.25 * np.sin(2 * np.pi * 1330 * t + 1) +
            0.05 * generator.standard_normal(len(t)))
    if channels == 1:
        return base[:, None]
    other = base * 0.8 + 0.02 * generator.standard_normal(len(t)) if correlated else \
        generator.standard_normal(len(t)) * 0.3
    return np.stack([base, other], axis=1)


def encode(samples, rate, subtype, level):
    buffer = io.BytesIO()
    soundfile.write(buffer, samples, rate, format="FLAC", subtype=subtype, compression_level=level)
    return buffer.getvalue()


def quantize(signal, bits):
    peak = 2 ** (bits - 1) - 1
    return np.clip(np.round(signal * peak), -peak - 1, peak).astype(np.int32)


def write_int(path, pcm, rate, subtype, level):
    shift = 32 - {"PCM_S8": 8, "PCM_16": 16, "PCM_24": 24}[subtype]
    buffer = io.BytesIO()
    soundfile.write(buffer, (pcm << shift).astype(np.int32), rate, format="FLAC", subtype=subtype,
                    compression_level=level)
    Path(path).write_bytes(buffer.getvalue())


class FlacTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.counter = 0

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def make(self, pcm, rate, subtype, level):
        type(self).counter += 1
        path = Path(self.directory.name) / f"clip{self.counter}.flac"
        write_int(path, pcm, rate, subtype, level)
        return path

    def decode(self, path):
        result = subprocess.run([str(TOOL), str(path)], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        header, _, rest = result.stdout.partition(b"\n")
        fields = dict(item.split("=") for item in header.decode().split())
        tail = rest.rfind(b"end=")
        pcm = np.frombuffer(rest[:tail], dtype="<i4").reshape(-1, 2)
        return fields, pcm, rest[tail:].strip()

    def check(self, pcm, rate, bits, subtype, level, channels):
        path = self.make(pcm, rate, subtype, level)
        fields, decoded, end = self.decode(path)
        self.assertEqual(fields["open"], "1")
        self.assertEqual((int(fields["rate"]), int(fields["channels"]), int(fields["bits"])),
                         (rate, channels, bits))
        self.assertEqual(int(fields["total"]), len(pcm))
        self.assertEqual(end, b"end=0")
        self.assertEqual(len(decoded), len(pcm))
        self.assertTrue(np.array_equal(decoded[:, 0], pcm[:, 0]))
        wanted = pcm[:, 1] if channels == 2 else pcm[:, 0]
        self.assertTrue(np.array_equal(decoded[:, 1], wanted))

    def test_every_compression_level_16_bit_stereo(self):
        pcm = quantize(music(1.5, 44100, 2), 16)
        for level in (0.0, 0.2, 0.4, 0.6, 0.8, 1.0):
            with self.subTest(level=level):
                self.check(pcm, 44100, 16, "PCM_16", level, 2)

    def test_24_bit_stereo_at_high_sample_rates(self):
        for rate in (48000, 96000, 192000):
            with self.subTest(rate=rate):
                self.check(quantize(music(0.6, rate, 2), 24), rate, 24, "PCM_24", 0.5, 2)

    def test_mono_and_8_bit(self):
        self.check(quantize(music(1.0, 44100, 1), 16), 44100, 16, "PCM_16", 0.5, 1)
        self.check(quantize(music(1.0, 22050, 2), 8), 22050, 8, "PCM_S8", 0.5, 2)

    def test_uncorrelated_stereo_noise_uses_plain_channels(self):
        self.check(quantize(music(1.0, 44100, 2, correlated=False), 16), 44100, 16, "PCM_16", 0.5, 2)

    def test_silence_and_constant_signal(self):
        self.check(np.zeros((30000, 2), dtype=np.int32), 44100, 16, "PCM_16", 0.5, 2)
        self.check(np.full((30000, 2), 1234, dtype=np.int32), 44100, 16, "PCM_16", 0.5, 2)

    def test_full_scale_square_wave_and_clipping(self):
        wave = np.where((np.arange(40000) // 50) % 2 == 0, 32767, -32768).astype(np.int32)
        self.check(np.stack([wave, -wave - 1], axis=1), 44100, 16, "PCM_16", 0.5, 2)

    def test_wasted_low_bits_are_restored(self):
        pcm = quantize(music(1.0, 44100, 2), 16) & ~0xF
        self.check(pcm, 44100, 16, "PCM_16", 0.5, 2)

    def test_file_shorter_than_one_block(self):
        for length in (1, 7, 100, 1000):
            with self.subTest(length=length):
                self.check(quantize(music(1.0, 44100, 2), 16)[:length], 44100, 16, "PCM_16", 0.5, 2)

    def test_random_full_range_samples(self):
        generator = np.random.default_rng(9)
        pcm = generator.integers(-32768, 32768, size=(20000, 2), dtype=np.int32)
        self.check(pcm, 44100, 16, "PCM_16", 0.5, 2)

    def test_leading_id3_tag_is_skipped(self):
        path = self.make(quantize(music(0.5, 44100, 2), 16), 44100, "PCM_16", 0.5)
        tag = b"ID3\x03\x00\x00" + bytes([0, 0, 0, 20]) + bytes(20)
        tagged = Path(self.directory.name) / "tagged.flac"
        tagged.write_bytes(tag + path.read_bytes())
        _, decoded, end = self.decode(tagged)
        _, plain, _ = self.decode(path)
        self.assertEqual(end, b"end=0")
        self.assertTrue(np.array_equal(decoded, plain))

    def test_not_flac_is_rejected(self):
        path = Path(self.directory.name) / "junk.flac"
        path.write_bytes(b"RIFF" + bytes(500))
        fields, _, _ = self.decode(path)
        self.assertEqual(fields["open"], "0")

    def test_damaged_frame_is_skipped_and_the_rest_still_decodes(self):
        pcm = quantize(music(2.0, 44100, 2), 16)
        path = self.make(pcm, 44100, "PCM_16", 0.5)
        data = bytearray(path.read_bytes())
        middle = len(data) // 2
        data[middle:middle + 4] = b"\x13\x37\xAB\xCD"
        damaged = Path(self.directory.name) / "damaged.flac"
        damaged.write_bytes(bytes(data))
        _, decoded, end = self.decode(damaged)
        self.assertEqual(end, b"end=0")
        self.assertGreater(len(decoded), len(pcm) // 2)
        self.assertLess(len(decoded), len(pcm))
        self.assertTrue(np.array_equal(decoded[:4096 * 3, 0], pcm[:4096 * 3, 0]))

    def test_truncated_and_corrupted_files_stay_in_bounds(self):
        generator = random.Random(3)
        base = self.make(quantize(music(0.4, 44100, 2), 16), 44100, "PCM_16", 0.5).read_bytes()
        mono = self.make(quantize(music(0.4, 44100, 1), 16), 44100, "PCM_16", 1.0).read_bytes()
        paths = []
        for data in (base, mono):
            for cut in [4, 8, 42, 60, 200, len(data) // 2, len(data) - 1] + \
                    [generator.randrange(len(data)) for _ in range(25)]:
                paths.append(data[:cut])
            for _ in range(150):
                damaged = bytearray(data)
                for _ in range(generator.randrange(1, 8)):
                    damaged[generator.randrange(len(damaged))] = generator.randrange(256)
                paths.append(bytes(damaged))
        names = []
        for index, data in enumerate(paths):
            path = Path(self.directory.name) / f"fuzz{index}.flac"
            path.write_bytes(data)
            names.append(str(path))
        result = subprocess.run([str(TOOL), "fuzz", *names], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace")[:1500])


if __name__ == "__main__":
    unittest.main()
