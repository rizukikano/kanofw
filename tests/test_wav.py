"""Host tests for src/media/wav.c: read WAV files made by libsndfile and compare every sample.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_wav.py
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
TOOL = ROOT / "build" / "wav_tool.exe"
BITS = {"PCM_U8": 8, "PCM_16": 16, "PCM_24": 24, "PCM_32": 32}


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "wav_tool.c"),
                    str(ROOT / "src" / "media" / "wav.c")], check=True)


def samples(frames, channels, bits, seed=1):
    generator = np.random.default_rng(seed)
    peak = 2 ** (bits - 1)
    return generator.integers(-peak, peak, size=(frames, channels), dtype=np.int64)


def wav_bytes(pcm, rate, subtype, container="WAV"):
    bits = BITS[subtype]
    buffer = io.BytesIO()
    soundfile.write(buffer, (pcm << (32 - bits)).astype(np.int32), rate, format=container,
                    subtype=subtype)
    return buffer.getvalue()


class WavTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.counter = 0

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def save(self, data):
        type(self).counter += 1
        path = Path(self.directory.name) / f"clip{self.counter}.wav"
        path.write_bytes(data)
        return path

    def decode(self, data, *arguments):
        result = subprocess.run([str(TOOL), *arguments, str(self.save(data))], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        header, _, rest = result.stdout.partition(b"\n")
        fields = dict(item.split("=") for item in header.decode().split())
        tail = rest.rfind(b"end=")
        pcm = np.frombuffer(rest[:tail], dtype="<i4").reshape(-1, 2) if tail > 0 else np.zeros((0, 2))
        return fields, pcm

    def check(self, frames, channels, rate, subtype, container="WAV"):
        bits = BITS[subtype]
        pcm = samples(frames, channels, bits)
        fields, decoded = self.decode(wav_bytes(pcm, rate, subtype, container))
        self.assertEqual((fields["open"], int(fields["rate"]), int(fields["channels"]),
                          int(fields["bits"]), int(fields["total"])),
                         ("1", rate, channels, bits, frames))
        self.assertEqual(len(decoded), frames)
        self.assertTrue(np.array_equal(decoded[:, 0], pcm[:, 0]))
        self.assertTrue(np.array_equal(decoded[:, 1], pcm[:, channels - 1]))

    def test_every_sample_size_in_stereo_and_mono(self):
        for subtype in BITS:
            for channels in (1, 2):
                with self.subTest(subtype=subtype, channels=channels):
                    self.check(7001, channels, 44100, subtype)

    def test_high_sample_rates_and_the_extensible_header(self):
        self.check(5000, 2, 192000, "PCM_24")
        self.check(5000, 2, 96000, "PCM_24", container="WAVEX")
        self.check(3000, 1, 48000, "PCM_16", container="WAVEX")

    def test_chunks_before_the_audio_and_an_odd_sized_one_are_skipped(self):
        pcm = samples(900, 2, 16)
        data = wav_bytes(pcm, 44100, "PCM_16")
        position = data.index(b"data")
        extra = b"LIST" + struct.pack("<I", 7) + b"INFOabc" + b"\x00"
        patched = data[:position] + extra + data[position:]
        patched = patched[:4] + struct.pack("<I", len(patched) - 8) + patched[8:]
        fields, decoded = self.decode(patched)
        self.assertEqual(fields["open"], "1")
        self.assertTrue(np.array_equal(decoded, pcm))

    def test_data_size_larger_than_the_file_plays_what_is_there(self):
        pcm = samples(1000, 2, 16)
        data = bytearray(wav_bytes(pcm, 44100, "PCM_16"))
        position = data.index(b"data")
        data[position + 4:position + 8] = struct.pack("<I", 0xFFFFFFFF)
        fields, decoded = self.decode(bytes(data[:len(data) - 398]))
        self.assertEqual(int(fields["total"]), 900)
        self.assertEqual(len(decoded), 900)
        self.assertTrue(np.array_equal(decoded, pcm[:len(decoded)]))

    def test_seeking_lands_on_a_frame_boundary(self):
        pcm = samples(4000, 2, 24)
        data = wav_bytes(pcm, 48000, "PCM_24")
        start = data.index(b"data") + 8
        _, decoded = self.decode(data, "seek", str(start + 6 * 1000 + 4))
        self.assertTrue(np.array_equal(decoded, pcm[1000:]))
        _, decoded = self.decode(data, "seek", "0")
        self.assertTrue(np.array_equal(decoded, pcm))
        _, decoded = self.decode(data, "seek", str(len(data) + 999))
        self.assertEqual(len(decoded), 0)

    def test_float_and_compressed_files_are_refused(self):
        buffer = io.BytesIO()
        soundfile.write(buffer, np.zeros((100, 2), dtype=np.float32), 44100, format="WAV",
                        subtype="FLOAT")
        self.assertEqual(self.decode(buffer.getvalue())[0]["open"], "0")
        buffer = io.BytesIO()
        soundfile.write(buffer, np.zeros((100, 2), dtype=np.int16), 44100, format="WAV",
                        subtype="IMA_ADPCM")
        self.assertEqual(self.decode(buffer.getvalue())[0]["open"], "0")

    def test_damaged_files_never_crash_or_read_out_of_range(self):
        generator = random.Random(4)
        source = wav_bytes(samples(600, 2, 16), 44100, "PCM_16")
        paths = []
        for _ in range(200):
            data = bytearray(source[:generator.choice((len(source), 20, 44, 46, 300))])
            for _ in range(generator.randrange(1, 8)):
                data[generator.randrange(min(len(data), 60))] = generator.randrange(256)
            paths.append(str(self.save(bytes(data))))
        for start in range(0, len(paths), 50):
            result = subprocess.run([str(TOOL), "fuzz", *paths[start:start + 50]],
                                    capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr[-500:])


if __name__ == "__main__":
    unittest.main()
