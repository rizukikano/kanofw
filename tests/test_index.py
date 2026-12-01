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
SOURCES = ["library/index.c", "library/playlist.c", "library/library_file.c", "media/tags.c", "media/text.c", "fs/fat.c"]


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
    saved = [row for row in rows if row[0] == "saved"]
    rows = [row for row in rows if row[0] != "saved"]
    summary = rows[0]
    return {
        "summary": [int(value) for value in summary[1:]],
        "artists": [row[1] for row in rows if row[0] == "artist"],
        "genres": [row[1] for row in rows if row[0] == "genre"],
        "albums": [row[1:] for row in rows if row[0] == "album"],
        "tracks": [row[1:] for row in rows if row[0] == "track"],
        "saved": [int(value) for value in saved[0][1:]] if saved else None,
        "playlists": {row[1]: row[2:] for row in rows if row[0] == "playlist"},
        "covers": {row[1]: int(row[2]) for row in rows if row[0] == "cover"},
        "signature": [int(value) for row in rows if row[0] == "signature" for value in row[1:]],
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

    def signature_of(self, tree, name, exfat=False, patch=None):
        image = Path(self.directory.name) / name
        data = bytearray(build_exfat_image(tree, sectors_per_cluster=8) if exfat
                         else build_image(tree, fat32=True, sectors_per_cluster=8))
        if patch is not None:
            patch(data)
        image.write_bytes(data)
        built, walked = self.run_index(image)["signature"]
        self.assertEqual(built, walked)
        return built

    def test_card_signature_is_stable_and_matches_the_quick_walk(self):
        first = self.signature_of(TREE, "same1.img")
        self.assertEqual(first, self.signature_of(TREE, "same2.img"))
        self.assertNotEqual(first, 0)

    def test_card_signature_changes_when_music_or_a_folder_cover_changes(self):
        base = self.signature_of(TREE, "base.img")
        added = dict(TREE)
        added["New.flac"] = flac("New", "Someone", "Fresh", 1)
        renamed = {("Recording 2.wav" if key == "Recording.wav" else key): value
                   for key, value in TREE.items()}
        longer = dict(TREE)
        longer["Recording.wav"] = wav_file(3)
        cover = dict(TREE)
        cover["cover.jpg"] = b"\xff\xd8\xff\xd9"
        signatures = {base}
        for index, tree in enumerate((added, renamed, longer, cover)):
            signatures.add(self.signature_of(tree, f"changed{index}.img"))
        self.assertEqual(len(signatures), 5)

    def test_card_signature_ignores_other_files_and_hidden_folders(self):
        base = self.signature_of(TREE, "plain.img")
        other = dict(TREE)
        other["notes.txt"] = b"different notes, longer than before"
        other[".Trash"] = {}
        self.assertEqual(base, self.signature_of(other, "other.img"))

    def test_card_signature_changes_when_a_song_is_retagged_in_place(self):
        def retag(data):
            position = data.index(b"RECORD~1WAV") if b"RECORD~1WAV" in data else data.index(b"RECORDINWAV")
            data[position + 22] ^= 0x21

        base = self.signature_of(TREE, "time0.img")
        self.assertNotEqual(base, self.signature_of(TREE, "time1.img", patch=retag))

    def test_card_signature_works_on_exfat(self):
        base = self.signature_of(TREE, "exfat0.img", exfat=True)
        added = dict(TREE)
        added["New.flac"] = flac("New", "Someone", "Fresh", 1)
        self.assertNotEqual(base, self.signature_of(added, "exfat1.img", exfat=True))

    def run_saved(self, image):
        result = subprocess.run([str(self.tool), str(image), "save"], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        return parse(result.stdout)

    def check_saved_library(self, name, build, **options):
        marker = bytes([0xA7]) * 65536
        tree = dict(TREE)
        tree["kanofw.lib"] = marker
        image = Path(self.directory.name) / name
        before = build(tree, **options)
        image.write_bytes(before)
        first = self.run_saved(image)
        self.assertEqual(first["saved"], [1, 0, 1])
        after = image.read_bytes()
        self.assertEqual(len(after), len(before))
        changed = [offset for offset in range(0, len(before), 512)
                   if before[offset:offset + 512] != after[offset:offset + 512]]
        self.assertTrue(changed)
        for offset in changed:
            self.assertEqual(before[offset:offset + 512], marker[:512], offset)
        second = self.run_saved(image)
        self.assertEqual(second["saved"], [1, 1, 0])
        self.assertEqual(image.read_bytes(), after)
        for key in ("summary", "artists", "genres", "albums", "tracks", "covers"):
            expected = first[key][:6] if key == "summary" else first[key]
            actual = second[key][:6] if key == "summary" else second[key]
            self.assertEqual(actual, expected, key)
        self.assertEqual(second["signature"][0], first["signature"][0])
        self.assertEqual(second["tracks"], self.run_index(image)["tracks"])
        return image, tree

    def test_library_is_saved_then_loaded_and_only_its_own_file_is_written(self):
        self.check_saved_library("saved32.img", build_image, fat32=True, sectors_per_cluster=8)

    def test_saved_library_works_in_a_fragmented_file_and_on_exfat(self):
        self.check_saved_library("saved_scatter.img", build_image, fat32=True,
                                 sectors_per_cluster=8, scatter={"kanofw.lib": True})
        self.check_saved_library("saved_exfat.img", build_exfat_image, sectors_per_cluster=8)
        self.check_saved_library("saved_exfat_scatter.img", build_exfat_image,
                                 sectors_per_cluster=8, scatter={"kanofw.lib": True})

    def test_a_changed_card_is_scanned_again_and_saved_again(self):
        image, tree = self.check_saved_library("resave.img", build_image, fat32=True,
                                               sectors_per_cluster=8)
        saved = image.read_bytes()
        tree["New.flac"] = flac("New", "Someone", "Fresh", 1)
        fresh = bytearray(build_image(tree, fat32=True, sectors_per_cluster=8))
        marker = bytes([0xA7]) * 512
        header = saved.index(b"NFWL")
        target = fresh.index(marker)
        fresh[target:target + 65536] = saved[header:header + 65536]
        image.write_bytes(fresh)
        again = self.run_saved(image)
        self.assertEqual(again["saved"], [1, 0, 1])
        self.assertEqual(again["summary"][0], 9)
        self.assertEqual(self.run_saved(image)["saved"], [1, 1, 0])

    def test_a_library_file_that_is_too_small_falls_back_to_scanning(self):
        tree = dict(TREE)
        tree["kanofw.lib"] = bytes(1024)
        image = Path(self.directory.name) / "small_lib.img"
        image.write_bytes(build_image(tree, fat32=True, sectors_per_cluster=8))
        for _ in range(2):
            library = self.run_saved(image)
            self.assertEqual(library["saved"], [1, 0, 0])
            self.assertEqual(library["summary"][0], 8)

    def test_m4a_files_are_indexed_with_their_tags(self):
        clip = Path(self.directory.name) / "clip.m4a"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i",
                        "sine=frequency=440:duration=3", "-c:a", "alac", "-metadata",
                        "title=Lossless Song", "-metadata", "artist=Apple Band", "-metadata",
                        "album=Core Album", "-metadata", "track=4", str(clip)], check=True)
        image = Path(self.directory.name) / "m4a.img"
        image.write_bytes(build_image({"Music": {"song.m4a": clip.read_bytes()}}, fat32=True,
                                      sectors_per_cluster=8))
        library = self.run_index(image)
        self.assertEqual(library["summary"][0], 1)
        album, disc, number, title, seconds, kind = library["tracks"][0][:6]
        self.assertEqual((album, number, title, seconds, kind),
                         ("Core Album", "4", "Lossless Song", "3", "4"))
        self.assertEqual(library["artists"], ["Apple Band"])

    def playlist_tree(self):
        tree = dict(TREE)
        music = dict(tree["Music"])
        music["Mix.m3u8"] = ("\ufeff#EXTM3U\r\n#EXTINF:1,x\r\n"
                             "Neon Harbor\\Midnight Circuit\\01 Afterglow.flac\r\n"
                             "../Recording.wav\r\nmissing.flac\r\n").encode("utf-8")
        compilation = dict(music["Compilation"])
        compilation["Comp.m3u"] = b"D:\\Old\\Place\\b.flac\n"
        music["Compilation"] = compilation
        tree["Music"] = music
        tree["b first.m3u"] = b"/Music/Compilation/a.flac\n#comment\n"
        tree["empty.m3u"] = b"#EXTM3U\nnothing.flac\n"
        return tree

    def test_playlists_resolve_relative_absolute_and_moved_paths(self):
        image = Path(self.directory.name) / "playlists.img"
        image.write_bytes(build_image(self.playlist_tree(), fat32=True, sectors_per_cluster=8))
        library = self.run_index(image)
        self.assertEqual(library["playlists"], {"b first": ["Song A"], "Comp": ["Song B"],
                                                "Mix": ["Afterglow", "Recording"]})
        self.assertEqual(list(library["playlists"]), ["b first", "Comp", "Mix"])
        self.assertEqual(library["summary"][0], 8)

    def test_editing_a_playlist_changes_the_card_signature(self):
        tree = self.playlist_tree()
        before = self.signature_of(tree, "pl1.img")
        tree["b first.m3u"] = b"/Music/Compilation/b.flac\n"
        self.assertNotEqual(before, self.signature_of(tree, "pl2.img"))

    def test_saved_library_keeps_its_playlists(self):
        image, tree = self.check_saved_library("pl_saved.img", build_image, fat32=True,
                                               sectors_per_cluster=8)
        del image
        tree = self.playlist_tree()
        tree["kanofw.lib"] = bytes([0xA7]) * 65536
        path = Path(self.directory.name) / "pl_saved2.img"
        path.write_bytes(build_image(tree, fat32=True, sectors_per_cluster=8))
        first = self.run_saved(path)
        second = self.run_saved(path)
        self.assertEqual(second["saved"], [1, 1, 0])
        self.assertEqual(second["playlists"], first["playlists"])
        self.assertEqual(len(second["playlists"]), 3)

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
