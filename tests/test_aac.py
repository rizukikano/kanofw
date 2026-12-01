"""Host tests for src/media/aac.c and src/media/mp4.c: AAC-LC in .m4a files made by ffmpeg are
decoded and compared with ffmpeg's own decode; hand-built frames are compared with a float
reference; the MP4 demuxer is checked against files rebuilt with other box layouts.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_aac.py
"""
import importlib.util
import json
import math
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build" / "aac_tool.exe"
MAX_SHIFT = 4200
TOLERANCE = 2.0
MUSIC_FOLDER = Path("D:/Music")
SOURCES = [ROOT / "tests" / "aac_tool.c", ROOT / "src" / "media" / "aac.c",
           ROOT / "src" / "media" / "aac_tables.c", ROOT / "src" / "media" / "mp4.c"]

WORST = {"max": 0.0, "square": 0.0, "count": 0}


def load_generator():
    spec = importlib.util.spec_from_file_location("make_aac_tables",
                                                  ROOT / "tools" / "make_aac_tables.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


GEN = load_generator()


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), *map(str, SOURCES)], check=True)


def music(seconds, rate, channels, seed=1, clicks=False, wide=False, noisy=False):
    generator = np.random.default_rng(seed)
    t = np.arange(int(seconds * rate)) / rate
    top = min(3000.0, rate * 0.2)
    base = (0.35 * np.sin(2 * np.pi * 440 * t) + 0.2 * np.sin(2 * np.pi * top * t + 1) +
            (0.2 if noisy else 0.03) * generator.standard_normal(len(t)))
    if clicks:
        for start in range(rate // 5, len(t) - 400, rate // 4):
            base[start:start + 300] += 0.4 * generator.standard_normal(300) * np.linspace(1, 0, 300)
    if channels == 1:
        return base[:, None]
    other = (0.3 * np.sin(2 * np.pi * 700 * t) + 0.1 * generator.standard_normal(len(t)) if wide
             else base * 0.8 + 0.01 * generator.standard_normal(len(t)))
    return np.stack([base, other], axis=1)


def run_ffmpeg(arguments, data=None):
    result = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", *arguments], input=data,
                            capture_output=True)
    if result.returncode != 0:
        raise RuntimeError(result.stderr.decode(errors="replace"))
    return result.stdout


def ffmpeg_encode(samples, rate, destination, extra=(), faststart=False, codec="aac"):
    pcm = (np.clip(samples, -1, 1) * 32767).astype("<i2")
    arguments = ["-f", "s16le", "-ar", str(rate), "-ac", str(pcm.shape[1]), "-i", "-",
                 "-c:a", codec, *extra]
    if faststart:
        arguments += ["-movflags", "+faststart"]
    run_ffmpeg([*arguments, str(destination)], pcm.tobytes())
    return Path(destination).read_bytes()


def ffmpeg_decode(path, channels, seconds=None):
    arguments = ["-i", str(path)]
    if seconds is not None:
        arguments += ["-t", str(seconds)]
    raw = run_ffmpeg([*arguments, "-f", "s16le", "-ac", str(channels), "-"])
    return np.frombuffer(raw, dtype="<i2").reshape(-1, channels).astype(np.float64)


def best_shift(ours, wanted):
    length = min(len(wanted) // 2, 4000)
    origin = len(wanted) // 2 - length // 2
    probe = wanted[origin:origin + length, 0]
    best = (None, float("inf"))
    for shift in range(MAX_SHIFT):
        if origin + shift + length > len(ours):
            break
        error = np.abs(ours[origin + shift:origin + shift + length, 0] - probe).mean()
        if error < best[1]:
            best = (shift, error)
    return best[0]


def be32(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def read_boxes(data, start=0, end=None):
    end = len(data) if end is None else end
    boxes = []
    offset = start
    while offset + 8 <= end:
        size, kind = struct.unpack_from(">I4s", data, offset)
        header = 8
        if size == 1:
            size = struct.unpack_from(">Q", data, offset + 8)[0]
            header = 16
        elif size == 0:
            size = end - offset
        boxes.append((kind.decode("latin1"), offset + header, offset + size, offset))
        offset += size
    return boxes


def find_box(data, path, start=0, end=None):
    current = (start, end)
    found = None
    for name in path:
        found = next((b for b in read_boxes(data, *current) if b[0] == name), None)
        if found is None:
            return None
        current = (found[1], found[2])
    return found


def make_box(kind, payload):
    return struct.pack(">I4s", 8 + len(payload), kind) + payload


def parse_units(data):
    stbl = find_box(data, ["moov", "trak", "mdia", "minf", "stbl"])
    body = lambda name: find_box(data, [name], stbl[1], stbl[2])
    stsz = body("stsz")
    default, count = struct.unpack_from(">II", data, stsz[1] + 4)
    sizes = ([default] * count if default else
             list(struct.unpack_from(f">{count}I", data, stsz[1] + 12)))
    stsc = body("stsc")
    runs_count = be32(data, stsc[1] + 4)
    runs = [struct.unpack_from(">III", data, stsc[1] + 8 + 12 * i) for i in range(runs_count)]
    stco = body("stco")
    chunk_count = be32(data, stco[1] + 4)
    offsets = list(struct.unpack_from(f">{chunk_count}I", data, stco[1] + 8))
    units = []
    index = 0
    for chunk in range(chunk_count):
        per_chunk = [r for r in runs if r[0] <= chunk + 1][-1][1]
        position = offsets[chunk]
        for _ in range(per_chunk):
            if index < len(sizes):
                units.append(data[position:position + sizes[index]])
                position += sizes[index]
                index += 1
    return units


def esds_of(data):
    stsd = find_box(data, ["moov", "trak", "mdia", "minf", "stbl", "stsd"])
    position = data.index(b"esds", stsd[1]) - 4
    return data[position:position + be32(data, position)]


def audio_specific_config(rate_index, channels):
    return struct.pack(">H", (2 << 11) | (rate_index << 7) | (channels << 3))


def make_esds(config):
    decoder_specific = b"\x05" + bytes([len(config)]) + config
    decoder_config = (b"\x04" + bytes([13 + len(decoder_specific)]) + b"\x40\x15\x00\x00\x00" +
                      struct.pack(">II", 0, 0) + decoder_specific)
    descriptor = b"\x03" + bytes([3 + len(decoder_config) + 3]) + b"\x00\x01\x00" + decoder_config
    descriptor += b"\x06\x01\x02"
    return make_box(b"esds", b"\x00\x00\x00\x00" + descriptor)


def sample_entry(esds, channels, rate, qt_style):
    fixed = (b"\x00" * 6 + struct.pack(">H", 1) + struct.pack(">HHI", 1 if qt_style else 0, 0, 0) +
             struct.pack(">HHHHI", channels, 16, 0, 0, (rate & 0xFFFF) << 16))
    if qt_style:
        extra = struct.pack(">IIII", 1024, 0, 0, 2)
        wave = make_box(b"wave", make_box(b"frma", b"mp4a") + make_box(b"mp4a", b"\x00" * 4) +
                        esds + make_box(b"\x00\x00\x00\x00", b""))
        return make_box(b"mp4a", fixed + extra + wave)
    return make_box(b"mp4a", fixed + esds)


def build_m4a(units, config, rate, channels, per_chunk=(1,), co64=False, moov_first=False,
              wide_mdat=False, mdat_to_eof=False, junk=False, qt_style=False, fixed_size=False,
              wide_moov=False):
    esds = make_esds(config)
    chunks = []
    index = 0
    step = 0
    while index < len(units):
        take = min(per_chunk[step % len(per_chunk)], len(units) - index)
        chunks.append((index, take))
        index += take
        step += 1
    runs = []
    for number, (_, take) in enumerate(chunks):
        if not runs or runs[-1][1] != take:
            runs.append((number + 1, take, 1))
    total = sum(len(u) for u in units)
    sizes = struct.pack(">II", 0, len(units)) + b"".join(struct.pack(">I", len(u)) for u in units)
    if fixed_size:
        sizes = struct.pack(">II", len(units[0]), len(units))
    stsz = make_box(b"stsz", b"\x00\x00\x00\x00" + sizes)
    stsc = make_box(b"stsc", b"\x00\x00\x00\x00" + struct.pack(">I", len(runs)) +
                    b"".join(struct.pack(">III", *run) for run in runs))
    stts = make_box(b"stts", b"\x00\x00\x00\x00" + struct.pack(">III", 1, len(units), 1024))
    stsd = make_box(b"stsd", b"\x00\x00\x00\x00" + struct.pack(">I", 1) +
                    sample_entry(esds, channels, rate, qt_style))
    mdhd = make_box(b"mdhd", b"\x00\x00\x00\x00" + struct.pack(">IIII", 0, 0, rate, len(units) * 1024) +
                    struct.pack(">HH", 0x55C4, 0))
    hdlr = make_box(b"hdlr", b"\x00\x00\x00\x00" + struct.pack(">I4s", 0, b"soun") + b"\x00" * 12 + b"\x00")
    ftyp = make_box(b"ftyp", b"M4A \x00\x00\x00\x00M4A mp42isom")
    extra = make_box(b"free", b"\x00" * 37) if junk else b""
    mdat_header = (struct.pack(">I4sQ", 1, b"mdat", total + 16) if wide_mdat
                   else struct.pack(">II", 0 if mdat_to_eof else total + 8, 0x6D646174))
    if mdat_to_eof:
        mdat_header = struct.pack(">I4s", 0, b"mdat")

    def moov(base):
        positions = []
        cursor = base
        for first, take in chunks:
            positions.append(cursor)
            cursor += sum(len(u) for u in units[first:first + take])
        if co64:
            table = make_box(b"co64", b"\x00\x00\x00\x00" + struct.pack(">I", len(positions)) +
                             b"".join(struct.pack(">Q", p) for p in positions))
        else:
            table = make_box(b"stco", b"\x00\x00\x00\x00" + struct.pack(">I", len(positions)) +
                             b"".join(struct.pack(">I", p) for p in positions))
        stbl = make_box(b"stbl", stsd + stts + stsc + stsz + table)
        minf = make_box(b"minf", make_box(b"smhd", b"\x00" * 8) + stbl)
        mdia = make_box(b"mdia", mdhd + hdlr + minf)
        udta = make_box(b"udta", make_box(b"meta", b"\x00" * 24)) if junk else b""
        content = make_box(b"mvhd", b"\x00" * 100) + make_box(b"trak", mdia) + udta
        if wide_moov:
            return struct.pack(">I4sQ", 1, b"moov", len(content) + 16) + content, positions
        return make_box(b"moov", content), positions

    prefix = ftyp + extra
    if moov_first:
        size = len(moov(0)[0])
        data_start = len(prefix) + size + len(mdat_header)
        box, positions = moov(data_start)
        head = prefix + box + mdat_header
    else:
        data_start = len(prefix) + len(mdat_header)
        box, positions = moov(data_start)
        head = prefix + mdat_header
    body = b"".join(units)
    result = head + body + (b"" if moov_first else box)
    expected = []
    for (first, take), start in zip(chunks, positions):
        position = start
        for unit in units[first:first + take]:
            expected.append((position, len(unit)))
            position += len(unit)
    return result, expected


class BitWriter:
    def __init__(self):
        self.bits = []

    def put(self, value, count):
        for shift in range(count - 1, -1, -1):
            self.bits.append((value >> shift) & 1)

    def align(self):
        while len(self.bits) % 8:
            self.bits.append(0)

    def to_bytes(self):
        self.align()
        return bytes(int("".join(map(str, self.bits[i:i + 8])), 2) for i in range(0, len(self.bits), 8))


CODEBOOKS = [GEN.parse_codebook(text) for text in GEN.CODEBOOKS]
BOOK_SHAPE = {1: (4, 1, False), 2: (4, 1, False), 3: (4, 2, True), 4: (4, 2, True),
              5: (2, 4, False), 6: (2, 4, False), 7: (2, 7, True), 8: (2, 7, True),
              9: (2, 12, True), 10: (2, 12, True), 11: (2, 16, True)}


def put_code(writer, book, symbol):
    length, word = CODEBOOKS[book][symbol]
    writer.put(word, length)


def put_values(writer, book, values):
    dimension, largest, unsigned = BOOK_SHAPE[book]
    modulus = largest + 1 if unsigned else 2 * largest + 1
    offset = 0 if unsigned else largest
    for start in range(0, len(values), dimension):
        group = values[start:start + dimension]
        symbol = 0
        for value in group:
            part = min(abs(value), largest) if unsigned else value + offset
            symbol = symbol * modulus + part
        put_code(writer, book, symbol)
        if unsigned:
            for value in group:
                if value != 0:
                    writer.put(1 if value < 0 else 0, 1)
        if book == 11:
            for value in group:
                if abs(value) >= 16:
                    extra = abs(value).bit_length() - 5
                    writer.put((1 << extra) - 1, extra)
                    writer.put(0, 1)
                    writer.put(abs(value) - (1 << (extra + 4)), extra + 4)


class Ics:
    def __init__(self, sequence=0, shape=0, groups=(1,), bands=(), pulse=None):
        self.sequence = sequence
        self.shape = shape
        self.groups = list(groups)
        self.bands = [list(group) for group in bands]
        self.pulse = pulse

    @property
    def max_sfb(self):
        return len(self.bands[0]) if self.bands else 0


def write_ics(writer, ics, rate_index):
    first_gain = next((band[1] for group in ics.bands for band in group if band[0] != 0), 100)
    writer.put(first_gain, 8)
    writer.put(0, 1)
    writer.put(ics.sequence, 2)
    writer.put(ics.shape, 1)
    short = ics.sequence == 2
    if short:
        writer.put(ics.max_sfb, 4)
        bits = 0
        window = 0
        for length in ics.groups:
            for member in range(length):
                if member != length - 1:
                    bits |= 1 << (6 - window)
                window += 1
        writer.put(bits, 7)
    else:
        writer.put(ics.max_sfb, 6)
        writer.put(0, 1)
    escape = 7 if short else 31
    bits = 3 if short else 5
    for group in ics.bands:
        band = 0
        while band < len(group):
            book = group[band][0]
            run = 1
            while band + run < len(group) and group[band + run][0] == book:
                run += 1
            writer.put(book, 4)
            remaining = run
            while remaining >= escape:
                writer.put(escape, bits)
                remaining -= escape
            writer.put(remaining, bits)
            band += run
    last = first_gain
    for group in ics.bands:
        for book, gain, _ in group:
            if book != 0:
                put_code(writer, 0, gain - last + 60)
                last = gain
    if ics.pulse is None:
        writer.put(0, 1)
    else:
        start, pulses = ics.pulse
        writer.put(1, 1)
        writer.put(len(pulses) - 1, 2)
        writer.put(start, 6)
        for offset, amplitude in pulses:
            writer.put(offset, 5)
            writer.put(amplitude, 4)
    writer.put(0, 1)
    writer.put(0, 1)
    for group in ics.bands:
        for book, _, windows in group:
            if book != 0:
                for values in windows:
                    put_values(writer, book, values)


def data_stream_element(count, aligned):
    def write(writer):
        writer.put(4, 3)
        writer.put(9, 4)
        writer.put(1 if aligned else 0, 1)
        writer.put(min(count, 255), 8)
        if count >= 255:
            writer.put(count - 255, 8)
        if aligned:
            writer.align()
        for index in range(count):
            writer.put((index * 37) & 255, 8)
    return write


def fill_element(count):
    def write(writer):
        writer.put(6, 3)
        if count < 15:
            writer.put(count, 4)
        else:
            writer.put(15, 4)
            writer.put(count - 14, 8)
        for index in range(count):
            writer.put((index * 11 + 5) & 255, 8)
    return write


def program_config_element(comment):
    def write(writer):
        writer.put(5, 3)
        writer.put(3, 4)
        writer.put(1, 2)
        writer.put(4, 4)
        counts = (2, 1, 1, 1, 2, 1)
        for value, width in zip(counts, (4, 4, 4, 2, 3, 4)):
            writer.put(value, width)
        writer.put(1, 1)
        writer.put(5, 4)
        writer.put(0, 1)
        writer.put(1, 1)
        writer.put(2, 3)
        for _ in range(sum(counts[:3])):
            writer.put(0b10110, 5)
        for _ in range(counts[3]):
            writer.put(0b1010, 4)
        for _ in range(counts[4]):
            writer.put(0b0110, 4)
        for _ in range(counts[5]):
            writer.put(0b11001, 5)
        writer.align()
        writer.put(len(comment), 8)
        for byte in comment:
            writer.put(byte, 8)
    return write


def single_frame(ics, rate_index):
    writer = BitWriter()
    writer.put(0, 3)
    writer.put(0, 4)
    write_ics(writer, ics, rate_index)
    writer.put(7, 3)
    return writer.to_bytes()


def silent_frame(rate_index):
    return single_frame(Ics(), rate_index)


def swb_table(rate_index, short):
    if short:
        return GEN.SWB_SHORT[GEN.RATE_SHORT[rate_index]]
    return GEN.SWB_LONG[GEN.RATE_LONG[rate_index]]


def random_values(generator, book, count):
    dimension, largest, unsigned = BOOK_SHAPE[book]
    if book == 11:
        values = []
        for _ in range(count):
            roll = generator.random()
            magnitude = (generator.randrange(0, 17) if roll < 0.6 else
                         generator.randrange(16, 200) if roll < 0.9 else generator.randrange(200, 8192))
            values.append(magnitude * generator.choice((-1, 1)))
        return values
    return [generator.randrange(-largest, largest + 1) if generator.random() < 0.7 else 0
            for _ in range(count)]


def random_ics(generator, rate_index, sequence, shape, gain_drop=0, groups=None):
    short = sequence == 2
    table = swb_table(rate_index, short)
    maximum = len(table) - 1
    max_sfb = generator.randrange(max(1, maximum // 2), maximum + 1)
    if short:
        groups = groups or [1] * 8
    else:
        groups = [1]
    bands = []
    last = None
    for length in groups:
        group = []
        for band in range(max_sfb):
            width = table[band + 1] - table[band]
            if generator.random() < 0.12:
                group.append((0, 0, None))
                continue
            book = generator.randrange(1, 12)
            windows = [random_values(generator, book, width) for _ in range(length)]
            peak = max(max(abs(v) for v in window) for window in windows)
            peak = max(peak, 1)
            gain = int(round(100 + 4 * math.log2(3e4 / peak ** (4 / 3)))) - gain_drop
            gain = max(0, min(255, gain))
            if last is not None:
                gain = max(last - 55, min(last + 55, gain))
            last = gain
            group.append((book, gain, windows))
        bands.append(group)
    return Ics(sequence, shape, groups, bands)


def dequantized(ics, rate_index):
    short = ics.sequence == 2
    table = swb_table(rate_index, short)
    stride = 128 if short else 1024
    spectra = np.zeros(8 * 128 if short else 1024)
    window = 0
    for length, group in zip(ics.groups, ics.bands):
        for band, (book, gain, windows) in enumerate(group):
            if book == 0:
                continue
            for member in range(length):
                values = np.array(windows[member], dtype=np.float64)
                start = (window + member) * stride + table[band]
                spectra[start:start + len(values)] = (np.sign(values) * np.abs(values) ** (4 / 3) *
                                                      2.0 ** ((gain - 100) / 4))
        window += length
    return spectra


def kbd_rising(length, alpha):
    half = length // 2
    kernel = np.i0(np.pi * alpha * np.sqrt(1 - ((np.arange(half + 1) - half / 2) / (half / 2)) ** 2))
    return np.sqrt(np.cumsum(kernel)[:half] / kernel.sum())


def rising(shape, length):
    if shape:
        return kbd_rising(length, 4 if length == 2048 else 6)
    return np.sin(np.pi / length * (np.arange(length // 2) + 0.5))


def inverse_mdct(spectrum):
    size = 2 * len(spectrum)
    n0 = (size / 2 + 1) / 2
    n = np.arange(size)[:, None]
    k = np.arange(size // 2)[None, :]
    return (2.0 / size) * (np.cos(2 * np.pi / size * (n + n0) * (k + 0.5)) @ spectrum)


def frame_signal(ics, rate_index, previous_shape):
    spectra = dequantized(ics, rate_index)
    if ics.sequence != 2:
        left = rising(previous_shape, 2048)
        right = rising(ics.shape, 2048)[::-1]
        short_left = rising(previous_shape, 256)
        short_right = rising(ics.shape, 256)[::-1]
        if ics.sequence == 0:
            window = np.concatenate([left, right])
        elif ics.sequence == 1:
            window = np.concatenate([left, np.ones(448), short_right, np.zeros(448)])
        else:
            window = np.concatenate([np.zeros(448), short_left[:128], np.ones(448), right])
        return inverse_mdct(spectra) * window
    result = np.zeros(2048)
    rise_current = rising(ics.shape, 256)
    for index in range(8):
        left = rising(previous_shape, 256) if index == 0 else rise_current
        window = np.concatenate([left, rise_current[::-1]])
        start = 448 + 128 * index
        result[start:start + 256] += inverse_mdct(spectra[index * 128:(index + 1) * 128]) * window
    return result


def expected_pcm(sequence_of_ics, rate_index):
    out = np.zeros(1024 * (len(sequence_of_ics) + 2))
    previous = sequence_of_ics[0].shape
    for index, ics in enumerate(sequence_of_ics):
        out[1024 * index:1024 * index + 2048] += frame_signal(ics, rate_index, previous)
        previous = ics.shape
    return out


class AacTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.counter = 0

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()
        if WORST["count"]:
            rms = math.sqrt(WORST["square"] / WORST["count"])
            print(f"\nlargest difference from ffmpeg: {WORST['max']:.0f} LSB, "
                  f"rms over {WORST['count']} samples: {rms:.3f} LSB")

    def path(self, suffix=".m4a"):
        type(self).counter += 1
        return Path(self.directory.name) / f"clip{self.counter}{suffix}"

    def save(self, data):
        path = self.path()
        path.write_bytes(data)
        return path

    def encode(self, samples, rate, extra=(), faststart=False, codec="aac"):
        path = self.path()
        ffmpeg_encode(samples, rate, path, extra, faststart, codec)
        return path

    def decode(self, path, *arguments):
        result = subprocess.run([str(TOOL), *arguments, str(path)], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        header, _, rest = result.stdout.partition(b"\n")
        fields = dict(item.split("=") for item in header.decode().split())
        tail = rest.rfind(b"end=")
        footer = dict(item.split("=") for item in rest[tail:].decode().split()) if tail >= 0 else {}
        pcm = np.frombuffer(rest[:tail if tail >= 0 else len(rest)], dtype="<i4").reshape(-1, 2)
        return fields, pcm.astype(np.float64), footer

    def compare(self, path, rate, channels, tolerance=TOLERANCE, stats=None):
        fields, ours, footer = self.decode(path)
        self.assertEqual(fields["open"], "1")
        self.assertEqual((int(fields["rate"]), int(fields["channels"]), int(fields["bits"])),
                         (rate, channels, 16))
        self.assertEqual(footer["end"], "0")
        self.assertEqual(footer["errors"], "0")
        wanted = ffmpeg_decode(path, channels)
        shift = best_shift(ours, wanted)
        count = min(len(wanted), len(ours) - shift)
        self.assertGreater(count, len(wanted) * 0.95)
        for channel in range(channels):
            difference = np.abs(ours[shift:shift + count, channel] - wanted[:count, channel])
            WORST["max"] = max(WORST["max"], difference.max())
            WORST["square"] += float((difference ** 2).sum())
            WORST["count"] += count
            self.assertLessEqual(difference.max(), tolerance, f"channel {channel}, shift {shift}")
        if channels == 1:
            self.assertTrue(np.array_equal(ours[:, 0], ours[:, 1]))
        if stats:
            for name, minimum in stats.items():
                self.assertGreater(int(footer[name]), minimum - 1, f"{name} {footer}")
        return fields, footer

    def run_mp4(self, path):
        result = subprocess.run([str(TOOL), "mp4", str(path)], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.decode().splitlines()
        header = dict(item.split("=") for item in lines[0].split())
        summary = dict(item.split("=") for item in lines[1].split()) if len(lines) > 1 else {}
        units = [tuple(map(int, line.split())) for line in lines[2:]]
        return header, summary, units

    def test_every_sample_rate_in_stereo(self):
        for rate in (48000, 44100, 32000, 24000, 22050, 16000, 11025, 8000):
            with self.subTest(rate=rate):
                path = self.encode(music(1.6, rate, 2, clicks=True), rate,
                                   ["-b:a", "96k", "-aac_pns", "0"])
                self.compare(path, rate, 2)

    def test_mono_at_several_rates(self):
        for rate in (48000, 44100, 32000, 22050, 8000):
            with self.subTest(rate=rate):
                path = self.encode(music(1.6, rate, 1, clicks=True), rate,
                                   ["-b:a", "64k", "-aac_pns", "0"])
                self.compare(path, rate, 1)

    def test_bit_rates_from_very_low_to_very_high(self):
        for bitrate in ("24k", "48k", "96k", "192k", "320k"):
            with self.subTest(bitrate=bitrate):
                path = self.encode(music(1.6, 44100, 2, clicks=True, wide=True), 44100,
                                   ["-b:a", bitrate, "-aac_pns", "0"])
                self.compare(path, 44100, 2)

    def test_encoder_search_methods(self):
        for coder in ("twoloop", "fast", "anmr"):
            with self.subTest(coder=coder):
                path = self.encode(music(1.6, 44100, 2, clicks=True), 44100,
                                   ["-b:a", "128k", "-aac_pns", "0", "-aac_coder", coder,
                                    "-strict", "-2"])
                self.compare(path, 44100, 2)

    def test_transients_use_start_short_and_stop_windows(self):
        path = self.encode(music(2.5, 44100, 2, clicks=True), 44100, ["-b:a", "128k", "-aac_pns", "0"])
        _, footer = self.compare(path, 44100, 2, stats={"short": 1, "start": 1, "stop": 1})
        self.assertGreater(int(footer["long"]), 3)

    def test_mid_side_stereo_forced_on_and_off(self):
        for flag, minimum in (("1", 1), ("0", 0)):
            with self.subTest(aac_ms=flag):
                path = self.encode(music(1.6, 44100, 2, clicks=True), 44100,
                                   ["-b:a", "128k", "-aac_pns", "0", "-aac_ms", flag, "-aac_is", "0"])
                _, footer = self.compare(path, 44100, 2, stats={"ms": minimum})
                if flag == "0":
                    self.assertEqual(footer["ms"], "0")

    def test_intensity_stereo_on_and_off(self):
        signal = music(2.0, 44100, 2, clicks=True, wide=True, noisy=True)
        for flag in ("1", "0"):
            with self.subTest(aac_is=flag):
                path = self.encode(signal, 44100, ["-b:a", "40k", "-aac_pns", "0", "-aac_is", flag])
                _, footer = self.compare(path, 44100, 2, stats={"is": 1 if flag == "1" else 0})
                if flag == "0":
                    self.assertEqual(footer["is"], "0")

    def test_temporal_noise_shaping_on_and_off(self):
        signal = music(3.0, 44100, 2, clicks=True)
        for flag in ("1", "0"):
            with self.subTest(aac_tns=flag):
                path = self.encode(signal, 44100, ["-b:a", "128k", "-aac_pns", "0", "-aac_tns", flag])
                _, footer = self.compare(path, 44100, 2, stats={"tns": 1 if flag == "1" else 0})
                if flag == "0":
                    self.assertEqual(footer["tns"], "0")

    def test_perceptual_noise_substitution_keeps_band_energy(self):
        signal = music(3.0, 44100, 2, clicks=True, noisy=True)
        path = self.encode(signal, 44100, ["-b:a", "64k", "-aac_pns", "1"])
        fields, ours, footer = self.decode(path)
        self.assertGreater(int(footer["pns"]), 100)
        wanted = ffmpeg_decode(path, 2)
        shift = best_shift(ours, wanted)
        count = min(len(wanted), len(ours) - shift)
        edges = [0, 500, 1500, 3000, 5000, 8000, 11000, 14000, 17000, 20000, 22050]
        window = np.hanning(2048)
        frequencies = np.fft.rfftfreq(2048, 1 / 44100)

        def energy(x):
            total = np.zeros(len(edges) - 1)
            for start in range(0, len(x) - 2048, 2048):
                power = np.abs(np.fft.rfft(x[start:start + 2048] * window)) ** 2
                for band in range(len(edges) - 1):
                    total[band] += power[(frequencies >= edges[band]) & (frequencies < edges[band + 1])].sum()
            return total

        for channel in range(2):
            ratio = 10 * np.log10(energy(ours[shift:shift + count, channel]) /
                                  energy(wanted[:count, channel]))
            self.assertLess(np.abs(ratio[:8]).max(), 1.0, ratio)
            self.assertLess(np.abs(ratio).max(), 3.0, ratio)

    def test_fast_start_and_moov_at_the_end_decode_the_same(self):
        signal = music(1.6, 44100, 2, clicks=True)
        plain = self.encode(signal, 44100, ["-b:a", "96k", "-aac_pns", "0"])
        fast = self.encode(signal, 44100, ["-b:a", "96k", "-aac_pns", "0"], faststart=True)
        raw = plain.read_bytes()
        fast_raw = fast.read_bytes()
        self.assertGreater(find_box(raw, ["moov"])[3], find_box(raw, ["mdat"])[3])
        self.assertLess(find_box(fast_raw, ["moov"])[3], find_box(fast_raw, ["mdat"])[3])
        self.compare(plain, 44100, 2)
        self.compare(fast, 44100, 2)
        _, first, _ = self.decode(plain)
        _, second, _ = self.decode(fast)
        self.assertTrue(np.array_equal(first, second))

    def test_decoding_is_repeatable(self):
        path = self.encode(music(1.0, 44100, 2, clicks=True), 44100, ["-b:a", "96k"])
        _, first, _ = self.decode(path)
        _, second, _ = self.decode(path)
        self.assertTrue(np.array_equal(first, second))

    def test_loud_material_saturates_instead_of_wrapping(self):
        loud = np.clip(music(1.6, 44100, 2, seed=4, clicks=True) * 3.0, -1.0, 1.0)
        path = self.encode(loud, 44100, ["-b:a", "256k", "-aac_pns", "0"])
        self.compare(path, 44100, 2)

    def test_duration_matches_the_container(self):
        path = self.encode(music(2.0, 44100, 2), 44100, ["-b:a", "96k"])
        probe = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=duration",
                                "-of", "json", str(path)], capture_output=True)
        seconds = float(json.loads(probe.stdout)["streams"][0]["duration"])
        fields, _, _ = self.decode(path)
        self.assertLess(abs(int(fields["duration"]) - seconds * 1000), 25)

    def test_struct_fits_the_memory_budget(self):
        path = self.encode(music(0.5, 44100, 2), 44100, ["-b:a", "96k"])
        fields, _, _ = self.decode(path)
        self.assertLessEqual(int(fields["struct"]), 48 * 1024)

    def test_seeking_resumes_with_the_exact_audio(self):
        path = self.encode(music(3.0, 44100, 2, clicks=True), 44100, ["-b:a", "96k", "-aac_pns", "0"])
        fields, whole, _ = self.decode(path)
        duration = int(fields["duration"])
        for position in (0, 1, 23, 500, 1234, 2000, duration - 100):
            with self.subTest(position=position):
                _, tail, footer = self.decode(path, "seek", str(position))
                unit = position * 44100 // 1000 // 1024
                self.assertEqual(footer["errors"], "0")
                self.assertTrue(np.array_equal(tail, whole[unit * 1024:]))

    def test_seeking_to_or_past_the_end_reads_nothing(self):
        path = self.encode(music(1.0, 44100, 2), 44100, ["-b:a", "96k"])
        fields, whole, _ = self.decode(path)
        blocks = len(whole) // 1024
        end_ms = blocks * 1024 * 1000 // 44100 + 1
        for position in (end_ms, end_ms + 5000, 4000000000):
            with self.subTest(position=position):
                _, tail, footer = self.decode(path, "seek", str(position))
                self.assertEqual(len(tail), 0)
                self.assertEqual(footer["end"], "0")
        _, tail, _ = self.decode(path, "seek", str(end_ms - 10))
        self.assertEqual(len(tail), 1024)

    def test_small_output_buffers_are_rejected(self):
        path = self.encode(music(0.5, 44100, 2), 44100, ["-b:a", "96k"])
        result = subprocess.run([str(TOOL), "cap", "1023", str(path)], capture_output=True)
        self.assertIn(b"capacity_result=-1", result.stdout)
        result = subprocess.run([str(TOOL), "cap", "1024", str(path)], capture_output=True)
        self.assertIn(b"capacity_result=1024", result.stdout)

    def test_a_broken_access_unit_is_skipped_and_decoding_continues(self):
        path = self.encode(music(2.0, 44100, 2, clicks=True), 44100, ["-b:a", "96k", "-aac_pns", "0"])
        raw = bytearray(path.read_bytes())
        stbl = find_box(bytes(raw), ["moov", "trak", "mdia", "minf", "stbl"])
        stsz = find_box(bytes(raw), ["stsz"], stbl[1], stbl[2])
        sizes = struct.unpack_from(">" + "I" * be32(raw, stsz[1] + 8), raw, stsz[1] + 12)
        stco = find_box(bytes(raw), ["stco"], stbl[1], stbl[2])
        start = be32(raw, stco[1] + 8) + sum(sizes[:9])
        raw[start:start + sizes[9]] = b"\xff" * sizes[9]
        _, whole, _ = self.decode(path)
        _, damaged, footer = self.decode(self.save(bytes(raw)))
        self.assertEqual(footer["errors"], "1")
        self.assertEqual(len(damaged), len(whole) - 1024)
        self.assertTrue(np.array_equal(damaged[:9 * 1024], whole[:9 * 1024]))
        self.assertTrue(np.array_equal(damaged[10 * 1024:], whole[11 * 1024:]))

    def test_alac_is_refused_by_the_decoder_but_found_by_the_demuxer(self):
        samples = music(1.5, 44100, 2)
        path = self.encode(samples, 44100, codec="alac")
        fields, pcm, _ = self.decode(path)
        self.assertEqual(fields["open"], "0")
        header, summary, units = self.run_mp4(path)
        self.assertEqual(header["codec"], "2")
        self.assertEqual(header["channels"], "2")
        self.assertEqual(header["rate"], "44100")
        self.assertEqual(len(header["config"]), 2 * 24)
        raw = path.read_bytes()
        mdat = find_box(raw, ["mdat"])
        self.assertEqual(int(summary["total"]), mdat[2] - mdat[1])
        self.assertEqual(int(summary["walked"]), int(header["samples"]))
        self.assertEqual(int(summary["mismatches"]), 0)
        self.assertEqual(int(summary["past"]), 0)
        self.assertEqual(units, [(a, b) for a, b in parse_offsets(raw)])
        mono = self.encode(music(1.0, 22050, 1), 22050, codec="alac")
        header, _, _ = self.run_mp4(mono)
        self.assertEqual((header["codec"], header["channels"], header["rate"]), ("2", "1", "22050"))

    def test_other_audio_object_types_and_layouts_are_refused(self):
        path = self.encode(music(0.8, 44100, 2), 44100, ["-b:a", "96k"])
        raw = path.read_bytes()
        header, _, _ = self.run_mp4(path)
        config = bytes.fromhex(header["config"])
        position = raw.index(config)
        patches = {"explicit sbr": b"\x2a\x10", "explicit ps": b"\xea\x10", "main profile": b"\x0a\x10",
                   "960 frames": b"\x12\x14", "scalable core": b"\x12\x12", "six channels": b"\x12\x30",
                   "invalid rate": b"\x16\x90", "explicit rate": b"\x17\x90", "pce layout": b"\x12\x00"}
        for name, patch in patches.items():
            with self.subTest(patch=name):
                data = bytearray(raw)
                data[position:position + 2] = patch
                fields, _, _ = self.decode(self.save(bytes(data)))
                self.assertEqual(fields["open"], "0")
        fields, _, _ = self.decode(path)
        self.assertEqual(fields["open"], "1")

    def test_files_without_an_audio_track_or_with_junk_are_refused(self):
        for data in (b"", b"\x00" * 100, bytes(range(256)) * 20, b"\x00\x00\x00\x08ftyp",
                     b"\x00\x00\x00\x10ftypM4A \x00\x00\x00\x00" + b"\x00\x00\x00\x08moov"):
            with self.subTest(size=len(data)):
                fields, _, _ = self.decode(self.save(data))
                self.assertEqual(fields["open"], "0")

    def test_box_layouts_do_not_change_the_decoded_audio(self):
        path = self.encode(music(5.0, 44100, 2, clicks=True), 44100,
                           ["-b:a", "96k", "-aac_pns", "0"])
        raw = path.read_bytes()
        units = parse_units(raw)
        self.assertGreater(len(units), 200)
        header, _, _ = self.run_mp4(path)
        config = bytes.fromhex(header["config"])[:2]
        _, wanted, _ = self.decode(path)
        layouts = {
            "one per chunk": dict(per_chunk=(1,)),
            "irregular chunks": dict(per_chunk=(1, 2, 3, 5, 1, 7, 4)),
            "stsc entry for every chunk": dict(per_chunk=tuple(range(1, 12))),
            "big chunks": dict(per_chunk=(40,)),
            "co64 offsets": dict(per_chunk=(3, 1, 2), co64=True),
            "co64 one per chunk": dict(per_chunk=(1,), co64=True),
            "moov first": dict(per_chunk=(2, 3), moov_first=True),
            "64-bit mdat size": dict(per_chunk=(2,), wide_mdat=True),
            "64-bit mdat size, moov first, co64": dict(per_chunk=(5, 1), wide_mdat=True,
                                                       moov_first=True, co64=True),
            "mdat to end of file": dict(per_chunk=(4,), moov_first=True, mdat_to_eof=True),
            "64-bit moov size": dict(per_chunk=(3,), wide_moov=True),
            "64-bit moov size, moov first": dict(per_chunk=(3, 2), wide_moov=True, moov_first=True,
                                                 co64=True),
            "free and udta boxes": dict(per_chunk=(2,), junk=True),
            "quicktime sample entry": dict(per_chunk=(2, 1), qt_style=True, junk=True),
        }
        for name, options in layouts.items():
            with self.subTest(layout=name):
                data, expected = build_m4a(units, config, 44100, 2, **options)
                rebuilt = self.save(data)
                header, summary, found = self.run_mp4(rebuilt)
                self.assertEqual(header["codec"], "1")
                self.assertEqual(int(header["samples"]), len(units))
                self.assertEqual(header["timescale"], "44100")
                self.assertEqual(int(summary["mismatches"]), 0)
                self.assertEqual(int(summary["past"]), 0)
                self.assertEqual(found, expected)
                _, pcm, footer = self.decode(rebuilt)
                self.assertTrue(np.array_equal(pcm, wanted))
        data, expected = build_m4a(units, config, 44100, 2, per_chunk=(3,))
        _, summary, found = self.run_mp4(self.save(data))
        self.assertEqual(found, expected)
        fixed = [units[0]] * 40
        data, expected = build_m4a(fixed, config, 44100, 2, per_chunk=(3, 2), fixed_size=True)
        header, summary, found = self.run_mp4(self.save(data))
        self.assertEqual(found, expected)
        self.assertEqual(int(summary["mismatches"]), 0)

    def test_rebuilt_files_are_valid_for_ffmpeg_too(self):
        path = self.encode(music(1.5, 44100, 2, clicks=True), 44100, ["-b:a", "96k", "-aac_pns", "0"])
        units = parse_units(path.read_bytes())
        header, _, _ = self.run_mp4(path)
        config = bytes.fromhex(header["config"])[:2]
        data, _ = build_m4a(units, config, 44100, 2, per_chunk=(2, 3), moov_first=True)
        rebuilt = self.save(data)
        _, original, _ = self.decode(path)
        wanted = ffmpeg_decode(rebuilt, 2)
        shift = best_shift(original, wanted)
        count = min(len(wanted), len(original) - shift)
        self.assertLessEqual(np.abs(original[shift:shift + count] - wanted[:count]).max(), TOLERANCE)

    def test_truncated_tables_and_chunk_offsets_end_cleanly(self):
        path = self.encode(music(1.5, 44100, 2, clicks=True), 44100, ["-b:a", "96k", "-aac_pns", "0"])
        raw = path.read_bytes()
        units = parse_units(raw)
        config = bytes.fromhex(self.run_mp4(path)[0]["config"])[:2]
        data, _ = build_m4a(units, config, 44100, 2, per_chunk=(2,))
        for cut in (len(data) - 1, len(data) - 100, len(data) // 2, 500, 120, 40):
            with self.subTest(cut=cut):
                fields, _, footer = self.decode(self.save(data[:cut]))
                self.assertIn(fields["open"], ("0", "1"))
        data, _ = build_m4a(units, config, 44100, 2, per_chunk=(2,), moov_first=True)
        for cut in (len(data) // 2, len(data) - 700, len(data) - 1):
            with self.subTest(cut=cut, moov_first=True):
                fields, pcm, footer = self.decode(self.save(data[:cut]))
                self.assertEqual(fields["open"], "1")
                self.assertGreater(len(pcm), 0)
                self.assertEqual(footer["end"], "0")

    def hand_built(self, ics_list, rate_index=4, channels=1, **options):
        rate = GEN.SAMPLE_RATES[rate_index]
        frames = [single_frame(ics, rate_index) for ics in ics_list]
        frames += [silent_frame(rate_index), silent_frame(rate_index)]
        data, _ = build_m4a(frames, audio_specific_config(rate_index, channels), rate, channels,
                            **options)
        return self.save(data), frames

    def check_hand_built(self, ics_list, rate_index=4, tolerance=1.0, loudest=500, **options):
        path = self.save_hand(ics_list, rate_index, **options)
        _, pcm, footer = self.decode(path)
        self.assertEqual(footer["errors"], "0")
        wanted = expected_pcm(ics_list, rate_index)
        count = 1024 * (len(ics_list) + 1)
        wanted = np.clip(np.round(wanted[:count]), -32768, 32767)
        self.assertEqual(len(pcm), 1024 * (len(ics_list) + 2))
        difference = np.abs(pcm[:count, 0] - wanted)
        self.assertLessEqual(difference.max(), tolerance, np.argmax(difference))
        self.assertTrue(np.array_equal(pcm[:, 0], pcm[:, 1]))
        self.assertGreater(np.abs(wanted).max(), loudest)
        return footer

    def save_hand(self, ics_list, rate_index, **options):
        return self.hand_built(ics_list, rate_index, **options)[0]

    def save_frames(self, frames, rate_index=4, channels=1):
        data, _ = build_m4a(frames, audio_specific_config(rate_index, channels),
                            GEN.SAMPLE_RATES[rate_index], channels)
        return self.save(data)

    def test_data_stream_fill_and_program_config_elements_are_skipped(self):
        generator = random.Random(4)
        ics_list = [random_ics(generator, 4, 0, 0) for _ in range(5)]
        plain_frames = [single_frame(ics, 4) for ics in ics_list] + [silent_frame(4)] * 2
        _, wanted, _ = self.decode(self.save_frames(plain_frames))
        extras = [
            [data_stream_element(5, False), fill_element(3)],
            [data_stream_element(300, True)],
            [fill_element(40), data_stream_element(0, True), fill_element(0)],
            [program_config_element(b"hello"), fill_element(15)],
            [program_config_element(b""), data_stream_element(255, False), fill_element(14),
             fill_element(16)],
        ]
        frames = []
        for ics, prefix in zip(ics_list, extras):
            writer = BitWriter()
            for element in prefix:
                element(writer)
            writer.put(0, 3)
            writer.put(0, 4)
            write_ics(writer, ics, 4)
            writer.put(6, 3)
            writer.put(0, 4)
            writer.put(1, 3)
            writer.put(7, 3)
            frames.append(writer.to_bytes())
        frames += [silent_frame(4)] * 2
        _, pcm, footer = self.decode(self.save_frames(frames))
        self.assertEqual(footer["errors"], "0")
        self.assertTrue(np.array_equal(pcm, wanted))

    def test_all_spectral_codebooks_and_escapes_match_a_float_reference(self):
        generator = random.Random(11)
        seen = set()
        for round_number in range(12):
            frames = [random_ics(generator, rate_index=4, sequence=0, shape=0) for _ in range(3)]
            footer = self.check_hand_built(frames)
            seen.update(i for i, count in enumerate(footer["books"].split(",")) if int(count))
        self.assertEqual(seen, set(range(0, 12)))

    def test_codebook_11_escape_values_up_to_the_largest_quantized_value(self):
        table = swb_table(4, False)
        width = table[21] - table[20]
        values = [8191, -8191, 4096, -4095, 16, -17, 31, 32, 63, 64, 1000, -2000]
        values += [0] * (width - len(values))
        bands = [(0, 0, None)] * 20 + [(11, 112, [values])]
        self.check_hand_built([Ics(0, 0, [1], [bands])], tolerance=1.0, loudest=100)

    def test_window_sequences_shapes_and_groupings_match_a_float_reference(self):
        generator = random.Random(5)
        order = [(0, 0), (1, 1), (2, 1), (2, 0), (3, 1), (0, 1), (1, 0), (2, 0), (3, 0), (0, 0),
                 (0, 1), (1, 1), (2, 1), (2, 1), (3, 1)]
        partitions = [[1] * 8, [8], [4, 4], [2, 1, 3, 2], [1, 7], [3, 3, 2]]
        frames = []
        for sequence, shape in order:
            groups = generator.choice(partitions) if sequence == 2 else None
            frames.append(random_ics(generator, 4, sequence, shape, groups=groups))
        footer = self.check_hand_built(frames)
        self.assertEqual(int(footer["short"]), 5)
        self.assertEqual(int(footer["start"]), 3)
        self.assertEqual(int(footer["stop"]), 3)

    def test_every_sample_rate_index_has_the_right_band_layout(self):
        generator = random.Random(9)
        for rate_index in range(12):
            with self.subTest(rate_index=rate_index):
                frames = [random_ics(generator, rate_index, 0, 0), random_ics(generator, rate_index, 1, 1),
                          random_ics(generator, rate_index, 2, 1), random_ics(generator, rate_index, 3, 0)]
                self.check_hand_built(frames, rate_index=rate_index)

    def test_pulse_data_equals_the_same_frame_without_it(self):
        generator = random.Random(3)
        rate_index = 4
        table = swb_table(rate_index, False)
        for round_number in range(8):
            base = random_ics(generator, rate_index, 0, 0)
            start = generator.randrange(2, 8)
            pulsed = [list(base.bands[0])]
            cursor = table[start]
            positions = []
            for _ in range(generator.randrange(1, 5)):
                offset = generator.randrange(0, 25)
                if cursor + offset >= table[base.max_sfb]:
                    break
                cursor += offset
                positions.append((offset, generator.randrange(1, 16), cursor))
            if not positions:
                continue
            for band in range(base.max_sfb):
                book, gain, windows = pulsed[0][band]
                touched = any(table[band] <= p[2] < table[band + 1] for p in positions)
                if touched or book == 0:
                    book = 11 if touched else 0
                    gain = 100 if touched else 0
                    windows = [[generator.randrange(-3, 4) for _ in range(table[band + 1] - table[band])]]
                    windows = [windows[0]] if touched else None
                pulsed[0][band] = (book, 100 if book else 0, windows)
            plain = [list(pulsed[0])]
            for _, amplitude, position in positions:
                band = max(b for b in range(base.max_sfb) if table[b] <= position)
                book, gain, windows = plain[0][band]
                row = list(windows[0])
                local = position - table[band]
                row[local] = row[local] + amplitude if row[local] > 0 else row[local] - amplitude
                plain[0][band] = (book, gain, [row])
            plain_ics = Ics(0, 0, [1], plain)
            pulsed_ics = Ics(0, 0, [1], pulsed,
                             pulse=(start, [(offset, amplitude) for offset, amplitude, _ in positions]))
            _, a, footer = self.decode(self.save_hand([plain_ics, plain_ics], rate_index))
            _, b, footer_pulse = self.decode(self.save_hand([pulsed_ics, pulsed_ics], rate_index))
            self.assertEqual(footer_pulse["pulse"], "2")
            self.assertEqual(footer_pulse["errors"], "0")
            self.assertTrue(np.array_equal(a, b))

    def test_pulse_start_beyond_the_last_band_or_in_short_blocks_is_an_error(self):
        generator = random.Random(2)
        ics = random_ics(generator, 4, 0, 0)
        ics.pulse = (60, [(0, 1)])
        path = self.save_hand([ics], 4)
        _, _, footer = self.decode(path)
        self.assertEqual(footer["errors"], "1")

    def test_corrupted_files_never_crash_or_read_out_of_range(self):
        generator = random.Random(7)
        sources = []
        for rate, channels, clicks in ((44100, 2, True), (22050, 1, False), (48000, 2, False)):
            sources.append(self.encode(music(0.7, rate, channels, clicks=clicks), rate,
                                       ["-b:a", "64k"]).read_bytes())
        paths = []
        for round_number in range(300):
            data = bytearray(sources[round_number % len(sources)])
            moov = find_box(bytes(data), ["moov"])
            mdat = find_box(bytes(data), ["mdat"])
            span = (moov[3], moov[2]) if round_number % 3 == 0 else (mdat[1], mdat[2])
            for _ in range(generator.randrange(1, 30)):
                position = generator.randrange(*span)
                data[position] = (generator.randrange(256) if generator.random() < 0.7
                                  else data[position] ^ (1 << generator.randrange(8)))
            if round_number % 10 == 9:
                data = data[:generator.randrange(len(data))]
            paths.append(str(self.save(bytes(data))))
        for start in range(0, len(paths), 50):
            result = subprocess.run([str(TOOL), "fuzz", *paths[start:start + 50]], capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr[-600:])

    def test_corrupted_hand_built_frames_never_crash(self):
        generator = random.Random(21)
        frames = [random_ics(generator, 4, 0, 0), random_ics(generator, 4, 1, 1),
                  random_ics(generator, 4, 2, 0, groups=[2, 6]), random_ics(generator, 4, 3, 1)]
        path = self.save_hand(frames, 4)
        raw = path.read_bytes()
        mdat = find_box(raw, ["mdat"])
        paths = []
        for _ in range(150):
            data = bytearray(raw)
            for _ in range(generator.randrange(1, 12)):
                data[generator.randrange(mdat[1], mdat[2])] = generator.randrange(256)
            paths.append(str(self.save(bytes(data))))
        for start in range(0, len(paths), 50):
            result = subprocess.run([str(TOOL), "fuzz", *paths[start:start + 50]], capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr[-600:])


def parse_offsets(raw):
    units = []
    stbl = find_box(raw, ["moov", "trak", "mdia", "minf", "stbl"])
    stsz = find_box(raw, ["stsz"], stbl[1], stbl[2])
    default, count = struct.unpack_from(">II", raw, stsz[1] + 4)
    sizes = [default] * count if default else list(struct.unpack_from(f">{count}I", raw, stsz[1] + 12))
    stsc = find_box(raw, ["stsc"], stbl[1], stbl[2])
    runs = [struct.unpack_from(">III", raw, stsc[1] + 8 + 12 * i) for i in range(be32(raw, stsc[1] + 4))]
    stco = find_box(raw, ["stco"], stbl[1], stbl[2])
    chunks = struct.unpack_from(f">{be32(raw, stco[1] + 4)}I", raw, stco[1] + 8)
    index = 0
    for number, offset in enumerate(chunks):
        per_chunk = [r for r in runs if r[0] <= number + 1][-1][1]
        for _ in range(per_chunk):
            if index < count:
                units.append((offset, sizes[index]))
                offset += sizes[index]
                index += 1
    return units


def real_aac_files():
    if not MUSIC_FOLDER.exists():
        return []
    found = []
    for path in sorted(MUSIC_FOLDER.rglob("*.m4a")):
        probe = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries",
                                "stream=codec_name,profile,channels,sample_rate", "-of", "json",
                                str(path)], capture_output=True)
        try:
            stream = json.loads(probe.stdout)["streams"][0]
        except (ValueError, KeyError, IndexError):
            continue
        if stream["codec_name"] == "aac" and stream.get("profile") == "LC" and stream["channels"] <= 2:
            found.append((path, int(stream["channels"]), int(stream["sample_rate"])))
    return found


class RealFileTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.files = real_aac_files()

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def test_real_music_files_match_ffmpeg(self):
        if len(self.files) < 5:
            self.skipTest(f"fewer than 5 AAC-LC .m4a files under {MUSIC_FOLDER} "
                          f"({len(self.files)} found)")
        step = max(1, len(self.files) // 8)
        chosen = self.files[::step][:8]
        checked = 0
        for index, (original, channels, rate) in enumerate(chosen):
            with self.subTest(file=index):
                copy = Path(self.directory.name) / f"real{index}.m4a"
                shutil.copyfile(original, copy)
                result = subprocess.run([str(TOOL), "limit", "900", str(copy)], capture_output=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                header, _, rest = result.stdout.partition(b"\n")
                fields = dict(item.split("=") for item in header.decode().split())
                self.assertEqual(fields["open"], "1", original.name)
                tail = rest.rfind(b"end=")
                footer = dict(item.split("=") for item in rest[tail:].decode().split())
                if int(footer["pns"]) > 0:
                    continue
                ours = np.frombuffer(rest[:tail], dtype="<i4").reshape(-1, 2).astype(np.float64)
                wanted = ffmpeg_decode(copy, channels, seconds=900 * 1024 / rate - 3)
                shift = best_shift(ours, wanted)
                count = min(len(wanted), len(ours) - shift)
                self.assertGreater(count, 30 * rate // 4)
                for channel in range(channels):
                    difference = np.abs(ours[shift:shift + count, channel] - wanted[:count, channel])
                    WORST["max"] = max(WORST["max"], difference.max())
                    WORST["square"] += float((difference ** 2).sum())
                    WORST["count"] += count
                    self.assertLessEqual(difference.max(), TOLERANCE, original.name)
                print(f"\nreal file {index}: {fields['rate']} Hz, {fields['channels']} ch, "
                      f"{int(footer['blocks'])} blocks, largest difference "
                      f"{difference.max():.0f} LSB, tools: ms={footer['ms']} is={footer['is']} "
                      f"tns={footer['tns']} short={footer['short']}")
                checked += 1
        print(f"\n{checked} real files checked of {len(self.files)} AAC-LC files found")
        self.assertGreaterEqual(checked, 5)


if __name__ == "__main__":
    unittest.main()
