"""Host tests for src/media/alac.c: decode ALAC packets from .m4a files, compare every sample with
the source PCM or with ffmpeg, and fuzz the decoder under UBSan.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_alac.py
"""
import os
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
TOOL = ROOT / "build" / "alac_tool.exe"
MUSIC = Path("D:/Music")
REAL_FILES_WANTED = 10
REAL_SECONDS = 20
CONTAINERS = {b"moov", b"trak", b"mdia", b"minf", b"stbl"}


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "alac_tool.c"),
                    str(ROOT / "src" / "media" / "alac.c")], check=True)


def boxes(data, start, end):
    position = start
    while position + 8 <= end:
        size, kind = struct.unpack(">I4s", data[position:position + 8])
        header = 8
        if size == 1:
            size = struct.unpack(">Q", data[position + 8:position + 16])[0]
            header = 16
        elif size == 0:
            size = end - position
        if size < header:
            return
        yield kind, position + header, position + size
        position += size


def find_tables(data, start, end, tables):
    for kind, body, stop in boxes(data, start, end):
        if kind in CONTAINERS:
            find_tables(data, body, stop, tables)
        elif kind in (b"stsd", b"stsz", b"stsc", b"stco", b"co64"):
            tables.setdefault(kind, data[body:stop])


def parse_m4a(data):
    tables = {}
    find_tables(data, 0, len(data), tables)
    stsd = tables[b"stsd"]
    entry = 8
    entry_size, entry_kind = struct.unpack(">I4s", stsd[entry:entry + 8])
    assert entry_kind == b"alac", entry_kind
    inner = entry + 8 + 28
    inner_size, inner_kind = struct.unpack(">I4s", stsd[inner:inner + 8])
    assert inner_kind == b"alac"
    config = stsd[inner + 12:inner + inner_size]
    stsz = tables[b"stsz"]
    fixed, count = struct.unpack(">II", stsz[4:12])
    sizes = [fixed] * count if fixed else list(struct.unpack(f">{count}I", stsz[12:12 + 4 * count]))
    stsc = tables[b"stsc"]
    runs = struct.unpack(f">{(len(stsc) - 8) // 4}I", stsc[8:8 + 4 * struct.unpack(">I", stsc[4:8])[0] * 3])
    runs = [runs[i:i + 3] for i in range(0, len(runs), 3)]
    if b"stco" in tables:
        chunk_count = struct.unpack(">I", tables[b"stco"][4:8])[0]
        chunks = struct.unpack(f">{chunk_count}I", tables[b"stco"][8:8 + 4 * chunk_count])
    else:
        chunk_count = struct.unpack(">I", tables[b"co64"][4:8])[0]
        chunks = struct.unpack(f">{chunk_count}Q", tables[b"co64"][8:8 + 8 * chunk_count])
    packets = []
    sample = 0
    for index, chunk_offset in enumerate(chunks):
        per_chunk = 0
        for first, samples, _ in runs:
            if first <= index + 1:
                per_chunk = samples
        offset = chunk_offset
        for _ in range(per_chunk):
            if sample >= count:
                break
            packets.append((offset, sizes[sample]))
            offset += sizes[sample]
            sample += 1
    return config, packets


def config_fields(config):
    frame_length, _, bits, _, _, _, channels = struct.unpack(">IBBBBBB", config[:10])
    rate = struct.unpack(">I", config[20:24])[0]
    return frame_length, bits, channels, rate


class AlacBase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.counter = 0

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def temp(self, suffix):
        type(self).counter += 1
        return Path(self.directory.name) / f"item{self.counter}{suffix}"

    def run_tool(self, mode, path, config, packets, *extra):
        job = self.temp(".txt")
        job.write_text(config.hex() + "\n" + "\n".join(f"{o} {s}" for o, s in packets) + "\n")
        return subprocess.run([str(TOOL), mode, str(path), str(job), *map(str, extra)],
                              capture_output=True)

    def decode(self, path, config, packets):
        result = self.run_tool("decode", path, config, packets)
        self.assertEqual(result.returncode, 0, result.stderr.decode())
        return np.frombuffer(result.stdout, dtype="<i4").reshape(-1, 2)


class EncodedTest(AlacBase):
    def encode(self, pcm, rate, bits, *args):
        wav = self.temp(".wav")
        m4a = self.temp(".m4a")
        subtype = "PCM_16" if bits == 16 else "PCM_24"
        data = pcm if bits == 16 else (pcm << 8).astype(np.int32)
        soundfile.write(str(wav), data.astype(np.int16 if bits == 16 else np.int32), rate,
                        subtype=subtype)
        fmt = ["-sample_fmt", "s16p" if bits == 16 else "s32p"]
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(wav), "-c:a", "alac", *fmt, *args,
                        str(m4a)], check=True)
        return m4a

    def roundtrip(self, pcm, rate, bits, *args):
        m4a = self.encode(pcm, rate, bits, *args)
        data = m4a.read_bytes()
        config, packets = parse_m4a(data)
        frame_length, config_bits, channels, config_rate = config_fields(config)
        self.assertEqual((config_bits, channels, config_rate), (bits, pcm.shape[1], rate))
        decoded = self.decode(m4a, config, packets)
        self.assertEqual(len(decoded), len(pcm))
        self.assertTrue(np.array_equal(decoded[:, 0], pcm[:, 0]))
        self.assertTrue(np.array_equal(decoded[:, 1], pcm[:, -1]))
        return config, packets, m4a

    @staticmethod
    def signal(kind, frames, rate, channels, bits, seed=1):
        generator = np.random.default_rng(seed)
        peak = 2 ** (bits - 1) - 1
        t = np.arange(frames) / rate
        if kind == "silence":
            wave = np.zeros((frames, channels))
        elif kind == "noise":
            wave = generator.uniform(-1, 1, (frames, channels))
        elif kind == "square":
            wave = np.where(np.sin(2 * np.pi * 50 * t) > 0, 0.99, -1.0)[:, None] * np.ones(channels)
        else:
            base = (0.5 * np.sin(2 * np.pi * 440 * t) + 0.25 * np.sin(2 * np.pi * 1330 * t + 1) +
                    0.01 * generator.standard_normal(frames))
            wave = np.stack([base, 0.7 * base + 0.02 * generator.standard_normal(frames)], axis=1)
            wave = wave[:, :channels] if channels == 2 else wave[:, :1]
        return np.clip(np.round(wave * peak), -peak - 1, peak).astype(np.int32)

    def test_music_matrix(self):
        for bits in (16, 24):
            for channels in (1, 2):
                for rate in (44100, 48000, 96000):
                    with self.subTest(bits=bits, channels=channels, rate=rate):
                        pcm = self.signal("music", 9000, rate, channels, bits)
                        self.roundtrip(pcm, rate, bits)

    def test_silence_and_partial_last_packet(self):
        for bits in (16, 24):
            for frames in (4096, 4097, 5000, 100, 1):
                with self.subTest(bits=bits, frames=frames):
                    config, packets, _ = self.roundtrip(self.signal("silence", frames, 44100, 2, bits),
                                                        44100, bits)
                    self.assertEqual(len(packets), (frames + 4095) // 4096)

    def test_noise_uses_escape_packets(self):
        for bits in (16, 24):
            for channels in (1, 2):
                with self.subTest(bits=bits, channels=channels):
                    pcm = self.signal("noise", 6000, 44100, channels, bits)
                    config, packets, _ = self.roundtrip(pcm, 44100, bits)
                    self.assertGreaterEqual(max(size for _, size in packets),
                                            4096 * channels * bits // 8)

    def test_square_wave_and_zero_runs(self):
        for bits in (16, 24):
            self.roundtrip(self.signal("square", 9000, 48000, 2, bits), 48000, bits)
        pcm = self.signal("music", 12000, 44100, 2, 16)
        pcm[3000:9000] = 0
        pcm[9000:9001] = 1
        self.roundtrip(pcm, 44100, 16)

    def test_encoder_settings(self):
        pcm16 = self.signal("music", 10000, 44100, 2, 16)
        pcm24 = self.signal("music", 10000, 44100, 2, 24)
        settings = [("-compression_level", "0"), ("-compression_level", "1"),
                    ("-compression_level", "2"), ("-min_prediction_order", "1",
                                                  "-max_prediction_order", "1"),
                    ("-min_prediction_order", "4", "-max_prediction_order", "8"),
                    ("-min_prediction_order", "30", "-max_prediction_order", "30"),
                    ("-lpc_type", "levinson"), ("-lpc_type", "cholesky"), ("-lpc_type", "fixed"),
                    ("-lpc_type", "none")]
        for args in settings:
            for bits, pcm in ((16, pcm16), (24, pcm24)):
                with self.subTest(args=args, bits=bits):
                    try:
                        self.roundtrip(pcm, 44100, bits, *args)
                    except subprocess.CalledProcessError:
                        self.skipTest(f"ffmpeg rejects {args}")

    def test_packet_order_is_irrelevant(self):
        for bits in (16, 24):
            pcm = self.signal("music", 20000, 44100, 2, bits)
            m4a = self.encode(pcm, 44100, bits)
            config, packets = parse_m4a(m4a.read_bytes())
            order = list(range(len(packets)))
            random.Random(5).shuffle(order)
            decoded = self.decode(m4a, config, [packets[i] for i in order])
            lengths = [4096] * (len(packets) - 1) + [len(pcm) - 4096 * (len(packets) - 1)]
            starts = np.cumsum([0] + lengths)
            position = 0
            for index in order:
                chunk = decoded[position:position + lengths[index]]
                self.assertTrue(np.array_equal(chunk[:, 0], pcm[starts[index]:starts[index] + lengths[index], 0]))
                position += lengths[index]

    def test_configure_rejects_bad_configs(self):
        pcm = self.signal("music", 5000, 44100, 2, 16)
        m4a = self.encode(pcm, 44100, 16)
        config, packets = parse_m4a(m4a.read_bytes())
        good = bytearray(config)
        edits = [(0, b"\0\0\0\0"), (0, struct.pack(">I", 4097)), (5, b"\x08"), (5, b"\x20"),
                 (9, b"\x00"), (9, b"\x03"), (20, b"\0\0\0\0")]
        for position, value in edits:
            bad = bytearray(good)
            bad[position:position + len(value)] = value
            result = self.run_tool("decode", m4a, bytes(bad), packets[:1])
            self.assertEqual(result.returncode, 4, (position, value))
        result = self.run_tool("decode", m4a, bytes(good[:23]), packets[:1])
        self.assertEqual(result.returncode, 4)
        result = self.run_tool("decode", m4a, bytes(good) + b"extra", packets[:1])
        self.assertEqual(result.returncode, 0)

    def test_fuzz_never_crashes(self):
        cases = [(16, 2, "music"), (24, 2, "music"), (16, 1, "music"), (24, 2, "noise"),
                 (16, 2, "silence")]
        for bits, channels, kind in cases:
            with self.subTest(bits=bits, channels=channels, kind=kind):
                pcm = self.signal(kind, 20000, 44100, channels, bits)
                m4a = self.encode(pcm, 44100, bits)
                config, packets = parse_m4a(m4a.read_bytes())
                result = self.run_tool("fuzz", m4a, config, packets, 7 + bits + channels, 300)
                self.assertEqual(result.returncode, 0, result.stderr.decode())


def ffprobe_alac(path):
    result = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries",
                             "stream=codec_name", "-of", "csv=p=0", str(path)], capture_output=True,
                            text=True)
    return result.stdout.strip() == "alac"


def pick_real_files():
    if not MUSIC.is_dir():
        return []
    by_folder = {}
    for root, _, names in os.walk(MUSIC):
        for name in sorted(names):
            if name.lower().endswith(".m4a"):
                by_folder.setdefault(root, []).append(Path(root) / name)
    folders = sorted(by_folder)
    random.Random(11).shuffle(folders)
    chosen = []
    for folder in folders:
        for candidate in by_folder[folder][:2]:
            if ffprobe_alac(candidate):
                chosen.append(candidate)
                break
        if len(chosen) >= REAL_FILES_WANTED:
            break
    return chosen


class RealFileTest(AlacBase):
    verified = []

    def test_real_files_match_ffmpeg(self):
        files = pick_real_files()
        if not files:
            self.skipTest("no ALAC .m4a files under D:\\Music")
        for source in files:
            with self.subTest(file=source.name.encode("ascii", "replace").decode()):
                copy = self.temp(".m4a")
                copy.write_bytes(source.read_bytes())
                config, packets = parse_m4a(copy.read_bytes())
                frame_length, bits, channels, rate = config_fields(config)
                wanted = -(-REAL_SECONDS * rate // frame_length)
                decoded = self.decode(copy, config, packets[:wanted])
                reference = subprocess.run(
                    ["ffmpeg", "-v", "error", "-i", str(copy), "-t", str(REAL_SECONDS), "-f", "s32le",
                     "-"], capture_output=True, check=True).stdout
                reference = np.frombuffer(reference, dtype="<i4").reshape(-1, channels)
                reference = reference >> (32 - bits)
                self.assertGreater(len(reference), rate * 5 if len(packets) > wanted else 0)
                count = min(len(reference), len(decoded))
                self.assertGreaterEqual(count, len(reference) - 1)
                self.assertTrue(np.array_equal(decoded[:count, 0], reference[:count, 0]))
                self.assertTrue(np.array_equal(decoded[:count, 1], reference[:count, -1]))
                type(self).verified.append(f"{source.parent.name}: {bits}-bit {channels}ch {rate}Hz")

    @classmethod
    def tearDownClass(cls):
        print("\nverified real files:")
        for line in cls.verified:
            print("  ", line.encode("ascii", "replace").decode())
        super().tearDownClass()


if __name__ == "__main__":
    unittest.main(verbosity=2)
