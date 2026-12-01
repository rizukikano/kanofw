"""Host tests for playing .m4a files end to end: src/media/mp4.c finds the packets and
src/media/alac.c decodes them; the samples must equal ffmpeg's, bit for bit.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_m4a.py
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build" / "m4a_tool.exe"
LIBRARY = Path(r"D:\Music")


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "m4a_tool.c"),
                    str(ROOT / "src" / "media" / "mp4.c"), str(ROOT / "src" / "media" / "alac.c")],
                   check=True)


def music(seconds, rate, channels, seed=3):
    generator = np.random.default_rng(seed)
    t = np.arange(int(seconds * rate)) / rate
    base = 0.4 * np.sin(2 * np.pi * 330 * t) + 0.05 * generator.standard_normal(len(t))
    other = 0.3 * np.sin(2 * np.pi * 500 * t + 1) + 0.05 * generator.standard_normal(len(t))
    return np.stack([base, other][:channels], axis=1)


def reference(path, bits, seconds=None):
    limit = ["-t", str(seconds)] if seconds else []
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), *limit, "-map", "0:a:0", "-f",
                          "s32le", "-"], capture_output=True, check=True).stdout
    pcm = np.frombuffer(raw, dtype="<i4")
    return pcm >> (32 - bits)


class M4aTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.counter = 0

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def path(self, suffix=".m4a"):
        type(self).counter += 1
        return Path(self.directory.name) / f"clip{self.counter}{suffix}"

    def encode(self, samples, rate, bits=16, extra=()):
        channels = samples.shape[1]
        source = self.path(".raw")
        source.write_bytes((samples * 2 ** 31 * 0.9).astype("<i4").tobytes())
        target = self.path()
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "s32le", "-ar", str(rate), "-ac",
                        str(channels), "-i", str(source), "-c:a", "alac", "-sample_fmt",
                        "s16p" if bits == 16 else "s32p", *extra, str(target)], check=True)
        return target

    def decode(self, path, first=0):
        result = subprocess.run([str(TOOL), str(path), str(first)], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr[-300:])
        header, _, rest = result.stdout.partition(b"\n")
        fields = {key: int(value) for key, value in
                  (item.split("=") for item in header.decode().split())}
        return fields, np.frombuffer(rest, dtype="<i4").reshape(-1, 2)

    def check(self, path, bits, channels, seconds=None):
        fields, ours = self.decode(path)
        self.assertEqual((fields["open"], fields["codec"], fields["bits"], fields["channels"]),
                         (1, 2, bits, channels))
        wanted = reference(path, bits, seconds).reshape(-1, channels)
        length = len(wanted) if seconds else len(ours)
        self.assertEqual(len(wanted) if not seconds else length, length)
        self.assertGreater(length, 1000)
        self.assertTrue(np.array_equal(ours[:length, 0], wanted[:length, 0]))
        self.assertTrue(np.array_equal(ours[:length, 1], wanted[:length, channels - 1]))
        return fields, ours

    def test_whole_files_match_bit_for_bit(self):
        for rate, bits, channels in ((44100, 16, 2), (48000, 24, 2), (96000, 24, 2), (44100, 16, 1)):
            with self.subTest(rate=rate, bits=bits, channels=channels):
                fields, ours = self.check(self.encode(music(2.3, rate, channels), rate, bits), bits,
                                          channels)
                self.assertEqual(fields["rate"], rate)
                self.assertEqual(len(ours), int(2.3 * rate))
                self.assertLess(abs(fields["duration"] - 2300), 3)

    def test_index_before_or_after_the_audio(self):
        samples = music(3.0, 44100, 2)
        self.check(self.encode(samples, 44100, extra=("-movflags", "+faststart")), 16, 2)
        self.check(self.encode(samples, 44100), 16, 2)

    def test_starting_at_a_later_packet_gives_the_same_samples(self):
        path = self.encode(music(4.0, 44100, 2), 44100)
        fields, whole = self.decode(path)
        for first in (1, 7, fields["packets"] - 1):
            _, part = self.decode(path, first)
            self.assertTrue(np.array_equal(part, whole[first * fields["frame"]:]))
        _, nothing = self.decode(path, fields["packets"])
        self.assertEqual(len(nothing), 0)

    def test_real_lossless_files_from_the_library(self):
        found = []
        for folder, _, names in os.walk(LIBRARY) if LIBRARY.exists() else ():
            for name in names:
                if name.lower().endswith(".m4a") and len(found) < 400:
                    found.append(Path(folder) / name)
        checked = 0
        for source in found[::max(1, len(found) // 60)]:
            copy = self.path()
            shutil.copyfile(source, copy)
            fields, _ = self.decode(copy) if copy.stat().st_size < 2 ** 31 else ({"codec": 0}, None)
            if fields["codec"] != 2 or fields["bits"] == 0:
                continue
            wanted = reference(copy, fields["bits"]).reshape(-1, fields["channels"])
            _, ours = self.decode(copy)
            self.assertEqual(len(ours), len(wanted), source)
            self.assertTrue(np.array_equal(ours[:, 0], wanted[:, 0]), source)
            self.assertTrue(np.array_equal(ours[:, 1], wanted[:, -1]), source)
            checked += 1
            if checked == 6:
                break
        if checked == 0:
            self.skipTest("no ALAC files under D:\\Music")


if __name__ == "__main__":
    unittest.main()
