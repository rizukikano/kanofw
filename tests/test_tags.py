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


PNG = b"\x89PNG\r\n\x1a\n" + bytes(range(100))
ASC_LC_44K_STEREO = bytes([0x12, 0x10])


def box(kind, body, wide=False):
    if wide:
        return struct.pack(">I", 1) + kind + struct.pack(">Q", len(body) + 16) + body
    return struct.pack(">I", len(body) + 8) + kind + body


def descriptor(tag, body):
    return bytes([tag, 0x80, 0x80, 0x80 | 0, len(body)]) + body


def esds(config):
    decoder = bytes([0x40, 0x15]) + bytes(11) + descriptor(5, config)
    return box(b"esds", bytes(4) + descriptor(3, b"\x00\x01\x00" + descriptor(4, decoder)))


def mp4_track(entry, handler=b"soun", timescale=44100, duration=44100 * 3, mdhd_version=0):
    if mdhd_version == 1:
        mdhd = bytes([1, 0, 0, 0]) + bytes(16) + struct.pack(">IQ", timescale, duration)
    else:
        mdhd = bytes(12) + struct.pack(">II", timescale, duration)
    hdlr = bytes(8) + handler + bytes(13)
    stsd = box(b"stsd", bytes(4) + struct.pack(">I", 1) + entry)
    stbl = box(b"stbl", stsd + box(b"stts", bytes(8)))
    mdia = box(b"mdia", box(b"mdhd", mdhd + bytes(4)) + box(b"hdlr", hdlr) +
               box(b"minf", stbl))
    return box(b"trak", box(b"tkhd", bytes(84)) + mdia)


def mp4a(config, channels=2, rate=44100):
    body = bytes(6) + struct.pack(">H", 1) + bytes(8) + struct.pack(">HHHH", channels, 16, 0, 0)
    return box(b"mp4a", body + struct.pack(">I", rate << 16) + esds(config))


def ilst_item(kind, data_type, payload):
    return box(kind, box(b"data", struct.pack(">II", data_type, 0) + payload))


def m4a_file(items, tracks, full_meta=True, mdat_first=False, wide_mdat=False):
    hdlr = box(b"hdlr", bytes(8) + b"mdir" + b"appl" + bytes(9))
    meta = box(b"meta", (bytes(4) if full_meta else b"") + hdlr + box(b"ilst", b"".join(items)))
    moov = box(b"moov", box(b"mvhd", bytes(100)) + b"".join(tracks) + box(b"udta", meta))
    mdat = box(b"mdat", bytes(3000), wide=wide_mdat)
    ftyp = box(b"ftyp", b"M4A " + bytes(4) + b"M4A isom")
    return ftyp + (mdat + moov if mdat_first else moov + mdat)


def ffmpeg_m4a(path, extra, cover=None, codec=("-c:a", "aac"), faststart=False):
    command = ["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
               "sine=frequency=440:sample_rate=44100:duration=2.5"]
    if cover is not None:
        command += ["-i", str(cover), "-map", "0", "-map", "1", "-c:v", "mjpeg",
                    "-disposition:v", "attached_pic"]
    command += [*codec, "-ac", "2", *extra]
    if faststart:
        command += ["-movflags", "+faststart"]
    subprocess.run(command + [str(path)], check=True)
    return path.read_bytes()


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
    "m4a_hand": m4a_file(
        [ilst_item(b"\xA9nam", 1, "夜の雨 Étude".encode()), ilst_item(b"\xA9ART", 1, b"Aria Lenz"),
         ilst_item(b"aART", 1, b"Various"), ilst_item(b"\xA9alb", 1, b"Night Album"),
         ilst_item(b"gnre", 0, struct.pack(">H", 9)), ilst_item(b"\xA9day", 1, b"20190704"),
         ilst_item(b"trkn", 0, struct.pack(">HHHH", 0, 3, 12, 0)),
         ilst_item(b"disk", 0, struct.pack(">HHH", 0, 2, 2)), ilst_item(b"covr", 14, PNG)],
        [mp4_track(bytes(40), handler=b"vide"),
         mp4_track(mp4a(ASC_LC_44K_STEREO), timescale=48000, duration=48000 * 61 + 24000,
                   mdhd_version=1)],
        full_meta=False, mdat_first=True, wide_mdat=True),
    "m4a_long": m4a_file(
        [ilst_item(b"\xA9nam", 1, ("é" * 300).encode()), ilst_item(b"\xA9gen", 1, b"Ambient"),
         ilst_item(b"gnre", 0, struct.pack(">H", 9))],
        [mp4_track(mp4a(bytes([0x11, 0x88]), channels=1, rate=48000))]),
    "m4a_he": m4a_file([], [mp4_track(mp4a(bytes([0x2B, 0x92, 0x08, 0x00])))]),
    "m4a_surround": m4a_file([], [mp4_track(mp4a(bytes([0x12, 0x30]), channels=6))]),
    "wav": wav_file(3, info=[("INAM", "Wave Title"), ("IART", "Wave Artist")]),
}


class TagsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cover = Path(cls.directory.name) / "cover.jpg"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "color=c=red:s=32x32", "-frames:v", "1", str(cover)], check=True)
        cls.cover = cover.read_bytes()
        metadata = ["-metadata", "title=Smoke & Velvet ♪", "-metadata", "artist=Ellis Trio",
                    "-metadata", "album=Blue Hour", "-metadata", "album_artist=Ellis Trio",
                    "-metadata", "genre=Jazz", "-metadata", "date=2018",
                    "-metadata", "track=4/9", "-metadata", "disc=1/2"]
        made = {
            "ff_tail": ffmpeg_m4a(Path(cls.directory.name) / "tail.m4a", metadata, cover),
            "ff_fast": ffmpeg_m4a(Path(cls.directory.name) / "fast.m4a", metadata, cover,
                                  faststart=True),
            "ff_alac16": ffmpeg_m4a(Path(cls.directory.name) / "alac16.m4a", metadata, cover,
                                    codec=("-c:a", "alac", "-sample_fmt", "s16p")),
            "ff_alac24": ffmpeg_m4a(Path(cls.directory.name) / "alac24.m4a", metadata,
                                    codec=("-c:a", "alac", "-sample_fmt", "s32p")),
            "ff_flac": ffmpeg_m4a(Path(cls.directory.name) / "flac.mp4", metadata,
                                  codec=("-c:a", "flac", "-strict", "-2")),
        }
        video = Path(cls.directory.name) / "video.mp4"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "color=c=blue:s=32x32:d=1", "-c:v", "mpeg4", str(video)], check=True)
        made["ff_video"] = video.read_bytes()
        SAMPLES.update(made)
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

    def test_m4a_ffmpeg_moov_at_end_and_faststart(self):
        for name in ("ff_tail", "ff_fast"):
            tags = self.tags(name)
            self.assertEqual(tags["format"], "m4a")
            self.assertEqual(tags["title"], "Smoke & Velvet ♪")
            self.assertEqual((tags["artist"], tags["album"], tags["album_artist"]),
                             ("Ellis Trio", "Blue Hour", "Ellis Trio"))
            self.assertEqual((tags["genre"], tags["year"], tags["track"], tags["disc"]),
                             ("Jazz", "2018", "4", "1"))
            self.assertEqual((tags["sample_rate"], tags["channels"], tags["bits"]),
                             ("44100", "2", "16"))
            self.assertLess(abs(int(tags["duration_ms"]) - 2500), 60)
            offset, size = int(tags["picture_offset"]), int(tags["picture_size"])
            self.assertEqual(SAMPLES[name][offset:offset + size], self.cover)
            self.assertEqual(tags["picture_front"], "1")

    def test_m4a_hand_built_boxes(self):
        tags = self.tags("m4a_hand")
        self.assertEqual(tags["format"], "m4a")
        self.assertEqual(tags["title"], "夜の雨 Étude")
        self.assertEqual((tags["artist"], tags["album_artist"], tags["album"]),
                         ("Aria Lenz", "Various", "Night Album"))
        self.assertEqual((tags["genre"], tags["year"], tags["track"], tags["disc"]),
                         ("Jazz", "2019", "3", "2"))
        self.assertEqual((tags["sample_rate"], tags["channels"]), ("44100", "2"))
        self.assertEqual(tags["duration_ms"], "61500")
        offset, size = int(tags["picture_offset"]), int(tags["picture_size"])
        self.assertEqual(SAMPLES["m4a_hand"][offset:offset + size], PNG)

    def test_m4a_long_title_text_genre_and_mono(self):
        tags = self.tags("m4a_long")
        self.assertEqual(tags["title"], "é" * ((128 - 1) // 2))
        self.assertEqual(tags["genre"], "Ambient")
        self.assertEqual((tags["sample_rate"], tags["channels"], tags["duration_ms"]),
                         ("48000", "1", "3000"))

    def test_m4a_alac_16_and_24_bit(self):
        for name, bits in (("ff_alac16", "16"), ("ff_alac24", "24")):
            tags = self.tags(name)
            self.assertEqual(tags["format"], "m4a")
            self.assertEqual((tags["title"], tags["artist"], tags["track"], tags["year"]),
                             ("Smoke & Velvet ♪", "Ellis Trio", "4", "2018"))
            self.assertEqual((tags["sample_rate"], tags["channels"], tags["bits"]),
                             ("44100", "2", bits))
            self.assertLess(abs(int(tags["duration_ms"]) - 2500), 60)
        tags = self.tags("ff_alac16")
        offset, size = int(tags["picture_offset"]), int(tags["picture_size"])
        self.assertEqual(SAMPLES["ff_alac16"][offset:offset + size], self.cover)

    def gain_file(self, name, codec, suffix, metadata, extra=()):
        path = Path(self.directory.name) / (name + suffix)
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "sine=frequency=440:sample_rate=44100:duration=1", "-ac", "2", *codec,
                        *metadata, *extra, str(path)], check=True)
        self.paths[name] = path
        return self.tags(name)

    def test_replay_gain_in_flac_mp3_and_m4a(self):
        both = ["-metadata", "REPLAYGAIN_TRACK_GAIN=-6.54 dB", "-metadata",
                "REPLAYGAIN_ALBUM_GAIN=+3.2 dB"]
        for name, codec, suffix in (("rg_flac", ("-c:a", "flac"), ".flac"),
                                    ("rg_mp3", ("-c:a", "libmp3lame"), ".mp3")):
            with self.subTest(name=name):
                extra = ("-id3v2_version", "3") if suffix == ".mp3" else ()
                tags = self.gain_file(name, codec, suffix, both, extra)
                self.assertEqual((tags["gain_flags"], tags["gain_track"], tags["gain_album"]),
                                 ("3", "-654", "320"))

    def test_replay_gain_in_m4a_freeform_atoms(self):
        def freeform(name, value):
            return box(b"----", box(b"mean", bytes(4) + b"com.apple.iTunes") +
                       box(b"name", bytes(4) + name) +
                       box(b"data", struct.pack(">II", 1, 0) + value))

        entry = mp4a(bytes([0x12, 0x10]))
        data = m4a_file([freeform(b"replaygain_track_gain", b"-6.54 dB"),
                         freeform(b"REPLAYGAIN_ALBUM_GAIN", b"+3.2 dB"),
                         freeform(b"REPLAYGAIN_TRACK_PEAK", b"0.99"),
                         ilst_item(b"\xa9nam", 1, b"Gain Song")], [mp4_track(entry)])
        path = Path(self.directory.name) / "rg_hand.m4a"
        path.write_bytes(data)
        self.paths["rg_hand"] = path
        tags = self.tags("rg_hand")
        self.assertEqual((tags["title"], tags["gain_flags"], tags["gain_track"], tags["gain_album"]),
                         ("Gain Song", "3", "-654", "320"))

    def test_replay_gain_absent_or_one_sided(self):
        tags = self.gain_file("rg_none", ("-c:a", "flac"), ".flac", ())
        self.assertEqual((tags["gain_flags"], tags["gain_track"]), ("0", "0"))
        tags = self.gain_file("rg_one", ("-c:a", "flac"), ".flac",
                              ["-metadata", "replaygain_album_gain=-1 dB"])
        self.assertEqual((tags["gain_flags"], tags["gain_album"]), ("2", "-100"))
        tags = self.gain_file("rg_bad", ("-c:a", "flac"), ".flac",
                              ["-metadata", "REPLAYGAIN_TRACK_GAIN=loud"])
        self.assertEqual(tags["gain_flags"], "0")

    def test_m4a_unsupported_streams_are_refused(self):
        for name in ("ff_flac", "ff_video", "m4a_he", "m4a_surround"):
            result = subprocess.run([str(TOOL), str(self.paths[name])], capture_output=True)
            self.assertEqual(result.returncode, 1, name)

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
                damaged = bytearray(data if name.startswith(("m4a", "ff_")) else data[:4096])
                for index in range(8):
                    low = max(0, len(damaged) - 4096) if index % 2 else 0
                    damaged[generator.randrange(low, len(damaged))] = generator.randrange(256)
                variants.append(bytes(damaged))
        paths = []
        for index, data in enumerate(variants):
            path = Path(self.directory.name) / f"variant{index}"
            path.write_bytes(data)
            paths.append(str(path))
        for start in range(0, len(paths), 100):
            result = subprocess.run([str(TOOL), "--quiet", *paths[start:start + 100]],
                                    capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace")[:2000])


if __name__ == "__main__":
    unittest.main()
