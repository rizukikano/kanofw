"""Host tests for src/library/covers.c: the in-memory album cover cache.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_covers.py
"""
import io
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fat_image import build_image  # noqa: E402
from test_tags import flac_file  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build" / "covers_tool.exe"
SOURCES = ["library/covers.c", "library/library_view.c", "library/index.c", "library/playlist.c", "library/library_file.c", "media/tags.c",
           "media/text.c", "media/jpeg.c", "media/jpeg_tables.c", "media/png.c", "fs/fat.c", "ui/gfx.c"]
COLORS = [(200, 30, 30), (30, 200, 30), (30, 30, 200), (200, 200, 30), (200, 30, 200),
          (30, 200, 200), (240, 240, 240), (120, 60, 20), (60, 120, 220), (220, 140, 60)]
NO_PICTURE, PROGRESSIVE, FOLDER_ART, PNG_ART, PNG_FOLDER_ART = 10, 11, 12, 13, 14
UNSUPPORTED_ART = 15
PNG_COLOR = (220, 120, 30)
PNG_FOLDER_COLOR = (90, 40, 200)
FOLDER_COLOR = (40, 160, 220)


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all",
                    *[f"-I{ROOT / 'src' / part}" for part in ("fs", "media", "library", "ui")],
                    "-o", str(TOOL), str(ROOT / "tests" / "covers_tool.c"),
                    *[str(ROOT / "src" / source) for source in SOURCES]], check=True)


def jpeg(color, size=200, **options):
    buffer = io.BytesIO()
    Image.new("RGB", (size, size), color).save(buffer, "JPEG", quality=92, **options)
    return buffer.getvalue()


def cmyk_jpeg():
    buffer = io.BytesIO()
    Image.new("CMYK", (64, 64), (10, 20, 30, 40)).save(buffer, "JPEG")
    return buffer.getvalue()


def png(color, size=300):
    buffer = io.BytesIO()
    Image.new("RGB", (size, size), color).save(buffer, "PNG")
    return buffer.getvalue()


def song(album, picture=None):
    comments = [f"TITLE=Song of {album}", "ARTIST=Tester", f"ALBUM={album}", "TRACKNUMBER=1"]
    pictures = [(3, picture)] if picture else []
    return flac_file(comments, rate=44100, bits=16, samples=44100 * 10, pictures=pictures)


def tree():
    files = {f"a{index}.flac": song(f"A{index}", jpeg(color))
             for index, color in enumerate(COLORS)}
    files["b.flac"] = song("B no picture")
    files["c.flac"] = song("C progressive", jpeg((9, 9, 9), progressive=True))
    files["g.flac"] = song("G cmyk", cmyk_jpeg())
    files["D folder"] = {"d.flac": song("D folder art"), "Cover.JPG": jpeg(FOLDER_COLOR)}
    files["e.flac"] = song("E embedded png", png(PNG_COLOR))
    files["F folder png"] = {"f.flac": song("F folder png"), "folder.png": png(PNG_FOLDER_COLOR)}
    return files


class CoversTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.image = Path(cls.directory.name) / "card.img"
        cls.image.write_bytes(build_image(tree(), fat32=True, sectors_per_cluster=8))

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_steps(self, *steps):
        result = subprocess.run([str(TOOL), str(self.image), *steps], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.decode().splitlines()
        self.assertEqual(lines[0], "before load: 0")
        self.assertEqual(lines[1], "loaded 16 tracks, 16 albums")
        return lines[2:]

    def assert_color(self, line, album, size, side):
        prefix, _, values = line.partition(": side ")
        self.assertEqual(prefix, f"want {album} {size}")
        got_side, _, red, green, blue = values.split()
        self.assertEqual(int(got_side), side)
        for got, wanted in zip((int(red), int(green), int(blue)), COLORS[album]):
            self.assertLess(abs(got - wanted), 16)

    def test_first_request_misses_then_the_cover_arrives_after_service(self):
        lines = self.run_steps("want:2:S", "wanted", "service", "wanted", "want:2:S")
        self.assertEqual(lines[:4], ["want 2 S: none", "wanted: 1", "service: 1", "wanted: 0"])
        self.assert_color(lines[4], 2, "S", 104)

    def test_large_cover_is_decoded_at_160(self):
        lines = self.run_steps("want:5:L", "service", "want:5:L")
        self.assert_color(lines[2], 5, "L", 160)

    def test_large_request_shows_the_small_cover_until_the_large_one_is_ready(self):
        lines = self.run_steps("want:1:S", "service", "want:1:L", "wanted", "service", "want:1:L")
        self.assert_color(lines[2], 1, "L", 104)
        self.assertEqual(lines[3:5], ["wanted: 1", "service: 1"])
        self.assert_color(lines[5], 1, "L", 160)

    def test_album_without_a_picture_is_asked_for_only_once(self):
        lines = self.run_steps(f"want:{NO_PICTURE}:S", "service", f"want:{NO_PICTURE}:S", "wanted")
        self.assertEqual(lines, [f"want {NO_PICTURE} S: none", "service: 0",
                                 f"want {NO_PICTURE} S: none", "wanted: 0"])

    def test_album_without_embedded_art_uses_the_cover_image_in_its_folder(self):
        lines = self.run_steps(f"want:{FOLDER_ART}:L", "service", f"want:{FOLDER_ART}:L")
        prefix, _, values = lines[2].partition(": side ")
        self.assertEqual(prefix, f"want {FOLDER_ART} L")
        side, _, *rgb = values.split()
        side, rgb = int(side), [int(value) for value in rgb]
        self.assertEqual(side, 160)
        for got, wanted in zip(rgb, FOLDER_COLOR):
            self.assertLess(abs(got - wanted), 16)

    def check_color_cover(self, album, color):
        lines = self.run_steps(f"want:{album}:L", "service", f"want:{album}:L")
        prefix, _, values = lines[2].partition(": side ")
        self.assertEqual(prefix, f"want {album} L")
        side, _, *rgb = values.split()
        self.assertEqual(int(side), 160)
        for got, wanted in zip((int(value) for value in rgb), color):
            self.assertLess(abs(got - wanted), 9)

    def test_embedded_png_cover_is_decoded(self):
        self.check_color_cover(PNG_ART, PNG_COLOR)

    def test_png_file_in_the_album_folder_is_used(self):
        self.check_color_cover(PNG_FOLDER_ART, PNG_FOLDER_COLOR)

    def test_cover_in_an_unsupported_format_falls_back_to_the_placeholder(self):
        lines = self.run_steps(f"want:{UNSUPPORTED_ART}:L", "service", f"want:{UNSUPPORTED_ART}:L",
                               "wanted")
        self.assertEqual(lines, [f"want {UNSUPPORTED_ART} L: none", "service: 0",
                                 f"want {UNSUPPORTED_ART} L: none", "wanted: 0"])

    def test_progressive_cover_is_decoded_at_full_slot_size(self):
        lines = self.run_steps(f"want:{PROGRESSIVE}:L", "service", f"want:{PROGRESSIVE}:L")
        prefix, _, values = lines[2].partition(": side ")
        self.assertEqual(prefix, f"want {PROGRESSIVE} L")
        side, _, *rgb = values.split()
        self.assertEqual(int(side), 160)
        for got in rgb:
            self.assertLess(abs(int(got) - 9), 9)

    def test_aborted_decode_stays_queued_and_succeeds_later(self):
        lines = self.run_steps("want:3:S", "abort", "wanted", "want:3:S", "service", "want:3:S")
        self.assertEqual(lines[:4], ["want 3 S: none", "abort: 0", "wanted: 1", "want 3 S: none"])
        self.assertEqual(lines[4], "service: 1")
        self.assert_color(lines[5], 3, "S", 104)

    def test_visible_covers_are_never_evicted_for_one_more(self):
        slots = 7
        steps = []
        for album in range(slots):
            steps += [f"want:{album}:S", "service"]
        steps += ["frame"] + [f"want:{album}:S" for album in range(slots + 1)] + ["frame", "service"]
        steps += [f"want:{album}:S" for album in range(slots + 1)]
        lines = self.run_steps(*steps)
        final = lines[-(slots + 1):]
        for album in range(slots):
            self.assert_color(final[album], album, "S", 104)
        self.assertEqual(final[slots], f"want {slots} S: none")

    def test_cover_not_drawn_for_two_frames_gives_its_slot_to_a_new_one(self):
        steps = []
        for album in range(8):
            steps += [f"want:{album}:S", "service"]
        steps += ["frame"] + [f"want:{album}:S" for album in range(1, 8)]
        steps += ["frame"] + [f"want:{album}:S" for album in range(1, 9)]
        steps += ["frame", "service", "want:8:S", "want:0:S", "want:1:S"]
        lines = self.run_steps(*steps)
        self.assert_color(lines[-3], 8, "S", 104)
        self.assertEqual(lines[-2], "want 0 S: none")
        self.assert_color(lines[-1], 1, "S", 104)


if __name__ == "__main__":
    unittest.main()
