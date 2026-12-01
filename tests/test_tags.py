"""Host tests for src/media/tags.c against FLAC, MP3 and WAV files built here.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_tags.py
"""
import random
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build" / "tags_tool.exe"
COVER = b"\xFF\xD8\xFF\xE0" + bytes(range(200)) + b"\xFF\xD9"


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "tags_tool.c"),
                    str(ROOT / "src" / "media" / "tags.c"), str(ROOT / "src" / "media" / "text.c")],
                   check=True)


def flac_block(kind, body, last=False):
    return bytes([kind | (0x80 if last else 0)]) + len(body).to_bytes(3, "big") + body


def flac_file(comments, rate=96000, channels=2, bits=24, samples=96000 * 245, pictures=()):
    packed = rate << 44 | (channels - 1) << 41 | (bits - 1) << 36 | samples
    streaminfo = struct.pack(">HH", 4096, 4096) + bytes(6) + packed.to_bytes(8, "big") + bytes(16)
    vendor = b"kanofw test"
    vorbis = struct.pack("<I", len(vendor)) + vendor + struct.pack("<I", len(comments))
    for comment in comments:
        data = comment.encode("utf-8")
        vorbis += struct.pack("<I", len(data)) + data
    blocks = [flac_block(0, streaminfo), flac_block(4, vorbis)]
    for kind, data in pictures:
        body = struct.pack(">I", kind) + struct.pack(">I", 10) + b"image/jpeg"
        body += struct.pack(">I", 0) + struct.pack(">IIII", 300, 300, 24, 0)
        body += struct.pack(">I", len(data)) + data
        blocks.append(flac_block(6, body))
    blocks.append(flac_block(1, bytes(64), last=True))
    return b"fLaC" + b"".join(blocks) + bytes(1000)


def syncsafe(value):
    return bytes([(value >> 21) & 0x7F, (value >> 14) & 0x7F, (value >> 7) & 0x7F, value & 0x7F])


def id3_text(encoding, text):
    if encoding == 0:
        return b"\x00" + text.encode("latin-1")
    if encoding == 1:
        return b"\x01\xff\xfe" + text.encode("utf-16-le") + b"\x00\x00"
    if encoding == 2:
        return b"\x02" + text.encode("utf-16-be")
    return b"\x03" + text.encode("utf-8") + b"\x00"


def id3v2(version, frames):
    body = b""
    for frame_id, data in frames:
        if version == 2:
            body += frame_id.encode() + len(data).to_bytes(3, "big") + data
        else:
            size = syncsafe(len(data)) if version == 4 else struct.pack(">I", len(data))
            body += frame_id.encode() + size + b"\x00\x00" + data
    body += bytes(64)
    return b"ID3" + bytes([version, 0, 0]) + syncsafe(len(body)) + body


def apic(picture_type, data, version=3):
    if version == 2:
        return b"\x00JPG" + bytes([picture_type]) + b"cover\x00" + data
    return b"\x00image/jpeg\x00" + bytes([picture_type]) + b"cover\x00" + data


MPEG1_128K = b"\xFF\xFB\x90\x00"
MPEG1_FRAME = 417
MPEG2_64K_MONO = b"\xFF\xF3\x80\xC0"
MPEG2_FRAME = 208


def mp3_frames(header, length, count, xing_frames=None, side_info=32):
    first = bytearray(header + bytes(length - 4))
    if xing_frames is not None:
        offset = 4 + side_info
        first[offset:offset + 12] = b"Xing" + struct.pack(">II", 1, xing_frames)
    return bytes(first) + (header + bytes(length - 4)) * (count - 1)


def id3v1(title, artist, album, year, track, genre):
    def field(text, size):
        return text.encode("latin-1")[:size].ljust(size, b"\x00")
    return (b"TAG" + field(title, 30) + field(artist, 30) + field(album, 30) +
            year.encode() + bytes(28) + bytes([0, track, genre]))


def wav_file(seconds, rate=48000, channels=2, bits=24, info=()):
    data = bytes(seconds * rate * channels * bits // 8)
    fmt = struct.pack("<HHIIHH", 1, channels, rate, rate * channels * bits // 8,
                      channels * bits // 8, bits)
    chunks = b"fmt " + struct.pack("<I", len(fmt)) + fmt
    if info:
        sub = b""
        for chunk_id, text in info:
            value = text.encode("utf-8") + b"\x00"
            sub += chunk_id.encode() + struct.pack("<I", len(value)) + value
            sub += b"\x00" if len(value) % 2 else b""
        chunks += b"LIST" + struct.pack("<I", len(sub) + 4) + b"INFO" + sub
    chunks += b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(chunks) + 4) + b"WAVE" + chunks


SAMPLES = {
    "flac": flac_file(
        ["TITLE=Café Noir", "artist=Ellis Trio", "ALBUM=Blue Hour Sessions",
         "ALBUMARTIST=Ellis Trio", "TRACKNUMBER=4/5", "DISCNUMBER=1", "DATE=2018-03-01",
         "GENRE=Jazz", "COMMENT=ignored"],
        pictures=[(0, b"other"), (3, COVER)]),
    "mp3_v23": id3v2(3, [("TIT2", id3_text(1, "Smoke & Velvet ♪")),
                         ("TPE1", id3_text(1, "Ellis Trio")), ("TALB", id3_text(0, "Été")),
                         ("TRCK", id3_text(0, "2")), ("TYER", id3_text(0, "2018")),
                         ("TCON", id3_text(0, "(8)")), ("APIC", apic(3, COVER))])
    + mp3_frames(MPEG1_128K, MPEG1_FRAME, 100, xing_frames=5000),
    "mp3_v24": id3v2(4, [("TIT2", id3_text(3, "Rain Étude 🎹")),
                         ("TPE1", id3_text(3, "Aria Lenz")),
                         ("TPE2", id3_text(3, "Various Artists")),
                         ("TDRC", id3_text(3, "2020-11-02")), ("TPOS", id3_text(3, "2/2")),
                         ("TCON", id3_text(2, "Classical"))])
    + mp3_frames(MPEG1_128K, MPEG1_FRAME, 300),
    "mp3_v22": id3v2(2, [("TT2", id3_text(0, "Old Tag")), ("TP1", id3_text(0, "Legacy")),
                         ("TRK", id3_text(0, "7")), ("PIC", apic(3, COVER, version=2))])
    + mp3_frames(MPEG2_64K_MONO, MPEG2_FRAME, 50),
    "mp3_v1": bytes(37) + mp3_frames(MPEG1_128K, MPEG1_FRAME, 120)
    + id3v1("Only V1 Title", "V1 Artist", "V1 Album", "1999", 9, 17),
    "wav": wav_file(3, info=[("INAM", "Wave Title"), ("IART", "Wave Artist")]),
}


class TagsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.paths = {}
        for name, data in SAMPLES.items():
            path = Path(cls.directory.name) / name
            path.write_bytes(data)
            cls.paths[name] = path

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def tags(self, name):
        result = subprocess.run([str(TOOL), str(self.paths[name])], capture_output=True)
        self.assertIn(result.returncode, (0, 1), result.stderr)
        rows = result.stdout.decode("utf-8").splitlines()
        return dict(row.split("=", 1) for row in rows)

    def test_flac_vorbis_comments_streaminfo_and_front_cover(self):
        tags = self.tags("flac")
        self.assertEqual(tags["format"], "flac")
        self.assertEqual(tags["title"], "Café Noir")
        self.assertEqual(tags["artist"], "Ellis Trio")
        self.assertEqual(tags["album"], "Blue Hour Sessions")
        self.assertEqual(tags["album_artist"], "Ellis Trio")
        self.assertEqual((tags["track"], tags["disc"], tags["year"]), ("4", "1", "2018"))
        self.assertEqual(tags["genre"], "Jazz")
        self.assertEqual((tags["sample_rate"], tags["channels"], tags["bits"]), ("96000", "2", "24"))
        self.assertEqual(tags["duration_ms"], "245000")
        offset, size = int(tags["picture_offset"]), int(tags["picture_size"])
        self.assertEqual(SAMPLES["flac"][offset:offset + size], COVER)
        self.assertEqual(tags["picture_front"], "1")

    def test_id3v23_utf16_latin1_numeric_genre_and_xing_duration(self):
        tags = self.tags("mp3_v23")
        self.assertEqual(tags["format"], "mp3")
        self.assertEqual(tags["title"], "Smoke & Velvet ♪")
        self.assertEqual(tags["album"], "Été")
        self.assertEqual((tags["track"], tags["year"], tags["genre"]), ("2", "2018", "Jazz"))
        self.assertEqual(tags["duration_ms"], str(5000 * 1152 * 1000 // 44100))
        self.assertEqual((tags["sample_rate"], tags["channels"]), ("44100", "2"))
        offset, size = int(tags["picture_offset"]), int(tags["picture_size"])
        self.assertEqual(SAMPLES["mp3_v23"][offset:offset + len(COVER)], COVER)
        self.assertGreaterEqual(size, len(COVER))

    def test_id3v24_utf8_emoji_utf16be_and_cbr_duration(self):
        tags = self.tags("mp3_v24")
        self.assertEqual(tags["title"], "Rain Étude 🎹")
        self.assertEqual(tags["album_artist"], "Various Artists")
        self.assertEqual((tags["year"], tags["disc"], tags["genre"]), ("2020", "2", "Classical"))
        self.assertEqual(tags["duration_ms"], str(300 * MPEG1_FRAME * 8000 // 128000))

    def test_id3v22_short_frames_and_mpeg2_mono(self):
        tags = self.tags("mp3_v22")
        self.assertEqual((tags["title"], tags["artist"], tags["track"]), ("Old Tag", "Legacy", "7"))
        self.assertEqual((tags["sample_rate"], tags["channels"]), ("22050", "1"))
        self.assertEqual(tags["duration_ms"], str(50 * MPEG2_FRAME * 8000 // 64000))
        offset = int(tags["picture_offset"])
        self.assertEqual(SAMPLES["mp3_v22"][offset:offset + len(COVER)], COVER)

    def test_id3v1_only_file_after_leading_junk(self):
        tags = self.tags("mp3_v1")
        self.assertEqual(tags["format"], "mp3")
        self.assertEqual((tags["title"], tags["artist"], tags["album"]),
                         ("Only V1 Title", "V1 Artist", "V1 Album"))
        self.assertEqual((tags["year"], tags["track"], tags["genre"]), ("1999", "9", "Rock"))
        self.assertEqual(tags["duration_ms"], str(120 * MPEG1_FRAME * 8000 // 128000))

    def test_wav_format_info_list_and_duration(self):
        tags = self.tags("wav")
        self.assertEqual(tags["format"], "wav")
        self.assertEqual((tags["title"], tags["artist"]), ("Wave Title", "Wave Artist"))
        self.assertEqual((tags["sample_rate"], tags["channels"], tags["bits"]), ("48000", "2", "24"))
        self.assertEqual(tags["duration_ms"], "3000")

    def test_unknown_data_is_rejected(self):
        path = Path(self.directory.name) / "junk"
        path.write_bytes(bytes(random.Random(3).randrange(1, 255) & 0xFE for _ in range(5000)))
        result = subprocess.run([str(TOOL), str(path)], capture_output=True)
        self.assertEqual(result.returncode, 1, result.stderr)

    def test_truncated_and_corrupted_files_never_read_out_of_range(self):
        generator = random.Random(11)
        variants = []
        for name, data in SAMPLES.items():
            for cut in sorted({0, 1, 3, 4, 9, 10, 11, 40, 100, len(data) // 2, len(data) - 1} |
                              {generator.randrange(len(data)) for _ in range(12)}):
                variants.append(data[:cut])
            for _ in range(25):
                damaged = bytearray(data[:4096])
                for _ in range(8):
                    damaged[generator.randrange(len(damaged))] = generator.randrange(256)
                variants.append(bytes(damaged))
        paths = []
        for index, data in enumerate(variants):
            path = Path(self.directory.name) / f"variant{index}"
            path.write_bytes(data)
            paths.append(str(path))
        result = subprocess.run([str(TOOL), "--quiet", *paths], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace")[:2000])


if __name__ == "__main__":
    unittest.main()
