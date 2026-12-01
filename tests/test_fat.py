"""Host tests for src/fat.c.

Run with the toolchain environment (it provides zig as the host C compiler):
    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_fat.py
"""
import random
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fat_image import build_exfat_image, build_image  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build" / "fat_tool.exe"


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-o", str(TOOL),
                    str(ROOT / "tests" / "fat_tool.c"), str(ROOT / "src" / "fs" / "fat.c")], check=True)



def pattern(size, seed):
    return bytes(random.Random(seed).randrange(256) for _ in range(size))


SONG = pattern(40000, 7)
LONGEST = "L" * 251 + ".txt"
UNICODE = "Café ☕ 日本 🎵.txt"
TREE = {
    "readme.txt": b"hello world\n",
    "UPPER.TXT": b"upper\n",
    "Mixed Case.Txt": b"mixed\n",
    "empty.bin": b"",
    UNICODE: b"unicode name",
    LONGEST: b"longest name",
    "gone.txt": b"deleted",
    "Music": {
        "Artist One": {
            "Album Title (2024)": {
                "01 - A Very Long Song Name That Needs Several Long Name Entries.flac": SONG,
            },
        },
        "short.mp3": pattern(1500, 3),
    },
    **{f"track{i:03d}.dat": pattern(10 + i, i) for i in range(70)},
}
EXPECTED_ROOT = {name for name in TREE if name != "gone.txt"}


class FatHostTest:
    exfat = False
    fat32 = True
    sectors_per_cluster = 1
    mbr = False

    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.image = Path(cls.directory.name) / "disk.img"
        scatter = {"01 - A Very Long Song Name That Needs Several Long Name Entries.flac": True}
        if cls.exfat:
            data = build_exfat_image(TREE, sectors_per_cluster=cls.sectors_per_cluster,
                                     mbr=cls.mbr, scatter=scatter, deleted={"gone.txt"})
        else:
            data = build_image(TREE, fat32=cls.fat32, sectors_per_cluster=cls.sectors_per_cluster,
                               mbr=cls.mbr, scatter=scatter, deleted={"gone.txt"})
        cls.image.write_bytes(data)

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_tool(self, command, path, *rest):
        encoded = "hex:" + path.encode("utf-8").hex()
        return subprocess.run([str(TOOL), str(self.image), command, encoded, *rest],
                              capture_output=True)

    def listing(self, path):
        """Directory sizes are left out: FAT reports 0, exFAT reports the allocated size."""
        result = self.run_tool("ls", path)
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = [line.split("\t") for line in result.stdout.decode().splitlines()]
        return {name: (kind, 0 if kind == "D" else int(size)) for kind, size, name in rows}

    def cat(self, path, offset, length):
        result = self.run_tool("cat", path, str(offset), str(length))
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def test_root_listing_has_every_live_name_and_no_deleted_or_label(self):
        root = self.listing("/")
        self.assertEqual(set(root), EXPECTED_ROOT)
        self.assertEqual(root["Music"], ("D", 0))
        self.assertEqual(root["readme.txt"], ("F", 12))
        self.assertEqual(root["track069.dat"], ("F", 79))

    def test_short_name_case_flags_and_long_names_keep_their_case(self):
        root = self.listing("/")
        self.assertIn("readme.txt", root)
        self.assertIn("UPPER.TXT", root)
        self.assertIn("Mixed Case.Txt", root)

    def test_name_of_255_characters(self):
        self.assertEqual(len(LONGEST), 255)
        self.assertEqual(self.cat("/" + LONGEST, 0, 100), b"longest name")
        self.assertIn(LONGEST, self.listing("/"))

    def test_unicode_name_is_listed_as_utf8_and_found(self):
        self.assertIn(UNICODE, self.listing("/"))
        self.assertEqual(self.cat("/" + UNICODE, 0, 100), b"unicode name")

    def test_contiguity_is_detected_and_the_file_still_reads_whole(self):
        path = ("/Music/Artist One/Album Title (2024)/"
                "01 - A Very Long Song Name That Needs Several Long Name Entries.flac")
        scattered = self.run_tool("probe", path)
        self.assertEqual(scattered.stdout, b"0\n" + SONG)
        packed = self.run_tool("probe", "/Music/short.mp3")
        self.assertEqual(packed.stdout, b"1\n" + pattern(1500, 3))

    def test_file_sectors_point_at_the_file_content_on_the_disk(self):
        image = self.image.read_bytes()
        scattered = ("/Music/Artist One/Album Title (2024)/"
                     "01 - A Very Long Song Name That Needs Several Long Name Entries.flac")
        for path, content in ((scattered, SONG), ("/Music/short.mp3", pattern(1500, 3))):
            result = self.run_tool("sectors", path)
            self.assertEqual(result.returncode, 0, result.stderr)
            sectors = [int(line) for line in result.stdout.split()]
            self.assertEqual(len(sectors), (len(content) + 511) // 512)
            stored = b"".join(image[sector * 512:sector * 512 + 512] for sector in sectors)
            self.assertEqual(stored[:len(content)], content)

    def test_whole_small_file(self):
        self.assertEqual(self.cat("/readme.txt", 0, 100), b"hello world\n")

    def test_lookup_ignores_case_and_extra_slashes(self):
        self.assertEqual(self.cat("//README.TXT", 0, 100), b"hello world\n")
        self.assertEqual(self.cat("/music/ARTIST one/album title (2024)/"
                                  "01 - a very long song name that needs several long name "
                                  "entries.FLAC", 0, 10), SONG[:10])

    def test_fragmented_long_named_file_reads_whole(self):
        path = ("/Music/Artist One/Album Title (2024)/"
                "01 - A Very Long Song Name That Needs Several Long Name Entries.flac")
        self.assertEqual(self.cat(path, 0, len(SONG)), SONG)

    def test_reads_across_sector_and_cluster_boundaries(self):
        path = ("/Music/Artist One/Album Title (2024)/"
                "01 - A Very Long Song Name That Needs Several Long Name Entries.flac")
        for offset, length in [(1, 1), (511, 2), (512, 512), (500, 3000), (2047, 4098),
                               (4096, 8192), (39999, 1), (12345, 6789), (0, 513)]:
            with self.subTest(offset=offset, length=length):
                self.assertEqual(self.cat(path, offset, length), SONG[offset:offset + length])

    def test_read_is_clamped_at_end_of_file(self):
        path = ("/Music/Artist One/Album Title (2024)/"
                "01 - A Very Long Song Name That Needs Several Long Name Entries.flac")
        self.assertEqual(self.cat(path, 39990, 100), SONG[39990:])
        self.assertEqual(self.cat(path, 40000, 10), b"")
        self.assertEqual(self.cat("/empty.bin", 0, 10), b"")

    def test_subdirectory_listing(self):
        music = self.listing("/Music")
        self.assertEqual(music, {"Artist One": ("D", 0), "short.mp3": ("F", 1500)})

    def test_directory_spanning_many_sectors_lists_everything(self):
        names = {name for name in self.listing("/") if name.startswith("track")}
        self.assertEqual(names, {f"track{i:03d}.dat" for i in range(70)})

    def test_every_small_file_has_its_content(self):
        for index in (0, 1, 33, 69):
            self.assertEqual(self.cat(f"/track{index:03d}.dat", 0, 200), pattern(10 + index, index))

    def test_missing_paths_fail(self):
        self.assertEqual(self.run_tool("cat", "/nope.txt", "0", "1").returncode, 2)
        self.assertEqual(self.run_tool("cat", "/gone.txt", "0", "1").returncode, 2)
        self.assertEqual(self.run_tool("ls", "/Music/missing").returncode, 2)
        self.assertEqual(self.run_tool("cat", "/readme.txt/x", "0", "1").returncode, 2)


class Fat32Test(FatHostTest, unittest.TestCase):
    pass


class Fat32PartitionedTest(FatHostTest, unittest.TestCase):
    mbr = True


class Fat16Test(FatHostTest, unittest.TestCase):
    fat32 = False
    sectors_per_cluster = 4


class Fat16PartitionedTest(FatHostTest, unittest.TestCase):
    fat32 = False
    sectors_per_cluster = 2
    mbr = True


class ExfatTest(FatHostTest, unittest.TestCase):
    exfat = True
    sectors_per_cluster = 8


class ExfatSmallClusterPartitionedTest(FatHostTest, unittest.TestCase):
    exfat = True
    sectors_per_cluster = 1
    mbr = True


if __name__ == "__main__":
    unittest.main()
