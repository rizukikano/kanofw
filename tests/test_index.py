"""Host tests for src/library/index.c: scan a FAT32 image of tagged files into a library.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_index.py
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fat_image import build_exfat_image, build_image  # noqa: E402
from test_tags import (MPEG1_128K, MPEG1_FRAME, flac_file, id3_text, id3v2,  # noqa: E402
                       mp3_frames, wav_file)

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
SOURCES = ["library/index.c", "media/tags.c", "media/text.c", "fs/fat.c"]


def compile_tool(name, defines=()):
    BUILD.mkdir(exist_ok=True)
    exe = BUILD / name
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", *defines,
                    *[f"-I{ROOT / 'src' / part}" for part in ("fs", "media", "library")],
                    "-o", str(exe), str(ROOT / "tests" / "index_tool.c"),
                    *[str(ROOT / "src" / source) for source in SOURCES]], check=True)
    return exe


def flac(title, artist, album, track, disc=1, year=2023, genre="Electronic", album_artist=None,
         seconds=200):
    comments = [f"TITLE={title}", f"ARTIST={artist}", f"ALBUM={album}", f"TRACKNUMBER={track}",
                f"DISCNUMBER={disc}", f"DATE={year}", f"GENRE={genre}"]
    if album_artist:
        comments.append(f"ALBUMARTIST={album_artist}")
    return flac_file(comments, rate=44100, bits=16, samples=44100 * seconds)


def mp3(title, artist, album, track, genre="Jazz"):
    return id3v2(3, [("TIT2", id3_text(1, title)), ("TPE1", id3_text(0, artist)),
                     ("TALB", id3_text(0, album)), ("TRCK", id3_text(0, str(track))),
                     ("TCON", id3_text(0, genre))]) + mp3_frames(MPEG1_128K, MPEG1_FRAME, 40)


UNTAGGED_MP3 = mp3_frames(MPEG1_128K, MPEG1_FRAME, 30)

TREE = {
    "Music": {
        "Neon Harbor": {
            "Midnight Circuit": {
                "02 Signal Lost.flac": flac("Signal Lost", "Neon Harbor", "Midnight Circuit", 2),
                "01 Afterglow.flac": flac("Afterglow", "Neon Harbor", "Midnight Circuit", 1),
                "cover.jpg": b"\xFF\xD8 not audio",
                "CD2": {
                    "01 Bonus.flac": flac("Bonus", "Neon Harbor", "Midnight Circuit", 1, disc=2),
                },
            },
        },
        "the beatles fan": {
            "Abbey.mp3": mp3("Something", "The Zebras", "Zoo Album", 3),
        },
        "Compilation": {
            "a.flac": flac("Song A", "Artist A", "Summer Mix", 1, album_artist="Various Artists",
                           genre="Pop"),
            "b.flac": flac("Song B", "Artist B", "Summer Mix", 2, album_artist="Various Artists",
                           genre="Pop"),
        },
        "Some Album": {
            "07 - Untagged Song.mp3": UNTAGGED_MP3,
        },
    },
    "Recording.wav": wav_file(2),
    ".Trash": {"deleted.flac": flac("Hidden", "Nobody", "Trash", 1)},
    "notes.txt": b"not music",
}


def parse(output):
    rows = [line.split("|") for line in output.decode("utf-8").splitlines()]
    summary = rows[0]
    return {
        "summary": [int(value) for value in summary[1:]],
        "artists": [row[1] for row in rows if row[0] == "artist"],
        "genres": [row[1] for row in rows if row[0] == "genre"],
        "albums": [row[1:] for row in rows if row[0] == "album"],
        "tracks": [row[1:] for row in rows if row[0] == "track"],
        "covers": {row[1]: int(row[2]) for row in rows if row[0] == "cover"},
    }


class IndexTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = compile_tool("index_tool.exe")
        cls.small_tool = compile_tool("index_tool_small.exe", ["-DINDEX_MAX_TRACKS=3"])
        cls.tiny_pool_tool = compile_tool("index_tool_pool.exe", ["-DPOOL_BYTES=90"])
        cls.directory = tempfile.TemporaryDirectory()
        cls.fat32 = Path(cls.directory.name) / "fat32.img"
        cls.fat32.write_bytes(build_image(TREE, fat32=True, sectors_per_cluster=8))
        cls.exfat = Path(cls.directory.name) / "exfat.img"
        cls.exfat.write_bytes(build_exfat_image(TREE, sectors_per_cluster=8))

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_index(self, image, tool=None):
        result = subprocess.run([str(tool or self.tool), str(image)], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        return parse(result.stdout)

    def test_counts_only_audio_outside_hidden_folders(self):
        library = self.run_index(self.fat32)
        tracks, albums, artists, genres, seen, truncated, progress = library["summary"]
        self.assertEqual((tracks, seen, truncated, progress), (8, 8, 0, 8))
        self.assertEqual((albums, artists, genres), (5, 4, 3))
        self.assertNotIn("Hidden", [track[3] for track in library["tracks"]])

    def test_albums_are_sorted_by_title_with_their_artist_year_genre_and_track_range(self):
        albums = self.run_index(self.fat32)["albums"]
        self.assertEqual([album[0] for album in albums],
                         ["Midnight Circuit", "Some Album", "Summer Mix", "Unknown album",
                          "Zoo Album"])
        self.assertEqual(albums[0][:4], ["Midnight Circuit", "Neon Harbor", "2023", "Electronic"])
        self.assertEqual(albums[0][4:], ["0", "3"])
        self.assertEqual(albums[2][1:4], ["Various Artists", "2023", "Pop"])

    def test_tracks_follow_album_order_then_disc_then_number(self):
        tracks = self.run_index(self.fat32)["tracks"]
        midnight = [(track[1], track[2], track[3]) for track in tracks if track[0] == "Midnight Circuit"]
        self.assertEqual(midnight, [("1", "1", "Afterglow"), ("1", "2", "Signal Lost"),
                                    ("2", "1", "Bonus")])
        self.assertEqual(tracks[0][4], "200")

    def test_compilation_is_one_album_under_its_album_artist(self):
        library = self.run_index(self.fat32)
        summer = [track[3] for track in library["tracks"] if track[0] == "Summer Mix"]
        self.assertEqual(summer, ["Song A", "Song B"])
        self.assertIn("Various Artists", library["artists"])
        self.assertNotIn("Artist A", library["artists"])

    def test_untagged_file_takes_title_and_number_from_its_name_and_album_from_its_folder(self):
        tracks = self.run_index(self.fat32)["tracks"]
        untagged = [track for track in tracks if track[0] == "Some Album"]
        self.assertEqual(len(untagged), 1)
        self.assertEqual((untagged[0][2], untagged[0][3]), ("7", "Untagged Song"))

    def test_root_file_without_tags_goes_to_unknown_album_and_artist(self):
        library = self.run_index(self.fat32)
        wav = [track for track in library["tracks"] if track[0] == "Unknown album"]
        self.assertEqual(wav[0][3], "Recording")
        self.assertEqual(wav[0][5], "3")
        self.assertIn("Unknown artist", library["artists"])

    def test_artists_sort_ignoring_a_leading_the_and_case(self):
        artists = self.run_index(self.fat32)["artists"]
        self.assertEqual(artists, sorted(artists, key=lambda name: name.lower().removeprefix("the ")))
        self.assertLess(artists.index("Unknown artist"), artists.index("The Zebras"))

    def test_a_cover_image_in_the_folder_belongs_to_its_album_and_to_its_disc_folders(self):
        covers = self.run_index(self.fat32)["covers"]
        self.assertEqual(covers["Midnight Circuit"], len(b"\xFF\xD8 not audio"))
        self.assertEqual(covers["Summer Mix"], 0)
        self.assertEqual(covers["Zoo Album"], 0)

    def test_exfat_card_gives_the_same_library(self):
        fat32 = self.run_index(self.fat32)
        exfat = self.run_index(self.exfat)
        strip = [track[:7] for track in fat32["tracks"]]
        self.assertEqual(strip, [track[:7] for track in exfat["tracks"]])
        self.assertEqual(fat32["albums"], exfat["albums"])

    def test_full_index_stops_cleanly_and_reports_truncation(self):
        library = self.run_index(self.fat32, self.small_tool)
        tracks, _, _, _, seen, truncated, _ = library["summary"]
        self.assertEqual((tracks, truncated), (3, 1))
        self.assertGreater(seen, 3)
        total = sum(int(album[5]) for album in library["albums"])
        self.assertEqual(total, 3)


    def test_full_name_pool_stops_cleanly_and_reports_truncation(self):
        library = self.run_index(self.fat32, self.tiny_pool_tool)
        tracks, _, _, _, seen, truncated, _ = library["summary"]
        self.assertEqual(truncated, 1)
        self.assertLess(tracks, 8)
        self.assertEqual(seen, 8)
        self.assertEqual(sum(int(album[5]) for album in library["albums"]), tracks)


if __name__ == "__main__":
    unittest.main()
