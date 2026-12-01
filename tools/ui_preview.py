"""Render the UI on the PC through scripted key presses and save PNG screenshots.

    ..\\toolchains\\.venv\\Scripts\\python.exe tools\\ui_preview.py

Steps: w:N (wheel), ok, back (double press), hold, vol:N, t:MS (wait), shot:NAME.
Writes build/preview/<name>.png and build/preview/sheet.png. Fails if strip rendering and
whole-frame rendering ever differ.
"""
import struct
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
OUT = BUILD / "preview"
TOOL = BUILD / "ui_host.exe"
FONT = ROOT / "out" / "sdcard" / "extra.fnt"
UI_SOURCES = sorted((ROOT / "src" / "ui").glob("*.c"))

SCENARIOS = [
    ["shot:01_home"],
    ["w:7", "shot:02_home_shelf"],
    ["w:13", "ok", "shot:03_home_playing"],
    ["w:5", "ok", "shot:04_album", "w:4", "shot:05_album_tracks"],
    ["w:5", "ok", "w:2", "ok", "shot:49_album_liked", "back", "t:2500", "shot:50_home_liked", "back", "w:2", "ok", "w:3", "shot:51_library_liked"],
    ["w:5", "ok", "w:3", "ok", "hold", "shot:06_player", "w:2", "ok", "shot:07_player_repeat",
     "w:-5", "ok", "w:5", "shot:19_player_scrub"],
    ["back", "w:1", "ok", "shot:08_explore"],
    ["back", "w:1", "ok", "w:5", "ok", "shot:09_genre"],
    ["back", "w:2", "ok", "shot:10_library_albums"],
    ["back", "w:2", "ok", "w:3", "ok", "shot:63_library_playlists", "w:1", "ok", "shot:64_playlist"],
    ["back", "w:2", "ok", "w:3", "spin:4", "spin:4", "spin:3", "t:400", "shot:43_letter_jump", "spin:-4", "spin:-4", "spin:-3", "spin:-1", "t:400", "shot:44_letter_back", "t:900", "shot:45_letter_gone"],
    ["back", "w:2", "ok", "w:1", "ok", "shot:11_library_artists", "w:2", "ok",
     "shot:12_artist"],
    ["w:13", "ok", "hold", "w:-4", "ok", "shot:13_liked_toast", "hold", "w:-12", "ok",
     "shot:14_liked"],
    ["w:1", "ok", "shot:15_liked_empty"],
    ["w:13", "ok", "vol:3", "shot:16_volume"],
    ["w:5", "ok", "w:3", "ok", "hold", "w:3", "shot:58_player_queue_button", "ok", "shot:59_up_next", "w:2", "hold", "shot:60_up_next_removed", "t:2500", "ok", "shot:61_up_next_jumped", "hold", "shot:62_back_to_player"],
    ["w:13", "ok", "back", "shot:17_nav_focus"],
    ["w:13", "ok", "w:5", "ok", "w:-16", "ok", "shot:18_history"],
    ["w:7", "ok", "shot:20_cjk_album", "w:5", "shot:23_cjk_tracks", "w:1", "ok", "hold",
     "shot:21_cjk_player"],
    ["back", "w:2", "ok", "w:1", "ok", "w:3", "shot:22_cjk_artists"],
    ["back", "w:3", "ok", "shot:24_settings", "ok", "w:-4", "shot:25_settings_adjust"],
    ["back", "w:3", "ok", "w:1", "ok", "ok", "w:2", "ok", "ok", "w:5", "shot:26_equalizer", "ok", "w:-3",
     "shot:29_equalizer_q"],
    ["lock", "shot:30_lock_idle", "w:1", "w:-1", "w:1", "shot:31_lock_progress", "t:3000", "shot:36_lock_reset", "w:6", "w:-6", "w:5", "shot:37_lock_almost", "w:1", "shot:32_unlocked"],
    ["w:13", "ok", "lock", "t:21000", "shot:33_lock_playing", "ok", "vol:2", "shot:34_lock_paused"],
    ["w:7", "ok", "w:6", "ok", "lock", "shot:35_lock_cjk"],
    ["back", "w:3", "ok", "w:11", "ok", "shot:55_diagnostics", "ok", "t:2500", "shot:56_stopwatch_running", "ok", "w:1", "ok", "shot:57_stopwatch_reset"],
    ["back", "w:3", "ok", "w:10", "shot:68_open_on_row", "w:2", "shot:66_rescan_row"],
    ["back", "w:3", "ok", "w:8", "ok", "w:1", "ok", "shot:67_button_rows"],
    ["back", "w:3", "ok", "w:10", "shot:66_rescan_row"],
    ["back", "w:3", "ok", "w:1", "ok", "w:1", "ok", "shot:52_eq_preset", "w:6", "ok", "shot:53_eq_slot_saved", "w:3", "shot:54_eq_bottom"],
    ["back", "w:3", "ok", "w:2", "ok", "shot:27_bluetooth", "w:3", "shot:28_bluetooth_devices"],
    ["back", "w:3", "ok", "w:5", "ok", "ok", "ok", "ok", "shot:47_accent_blue", "back", "back", "shot:48_home_blue"],
    ["back", "w:3", "ok", "w:7", "ok", "ok", "t:1000", "shot:38_settings_power", "w:2", "ok", "shot:39_settings_unplug", "w:3", "t:600", "shot:40_settings_battery", "w:9", "t:600", "shot:41_settings_about", "w:-1", "t:600", "shot:42_settings_back"],
]


def compile_tool():
    BUILD.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-trap=all",
                    f"-I{ROOT / 'src' / 'ui'}", f"-I{ROOT / 'src' / 'fs'}", f"-I{ROOT / 'src' / 'media'}", "-o", str(TOOL), str(ROOT / "tests" / "ui_host.c"), str(ROOT / "tests" / "library_sample.c"), str(ROOT / "tests" / "audio_sim.c"), str(ROOT / "src" / "media" / "eq_tables.c"), str(ROOT / "src" / "media" / "eq.c"),
                    *map(str, UI_SOURCES)], check=True)


def to_png(raw_path, png_path):
    data = raw_path.read_bytes()
    pixels = struct.unpack(f"<{len(data) // 2}H", data)
    image = Image.new("RGB", (240, 320))
    image.putdata([((p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31)
                   for p in pixels])
    image.save(png_path)
    raw_path.unlink()
    return image


def contact_sheet(images):
    columns = 5
    rows = (len(images) + columns - 1) // columns
    sheet = Image.new("RGB", (columns * 252, rows * 344), (40, 40, 40))
    draw = ImageDraw.Draw(sheet)
    for index, (name, image) in enumerate(images):
        x, y = index % columns * 252 + 6, index // columns * 344 + 20
        sheet.paste(image, (x, y))
        draw.text((x, y - 16), name, fill=(230, 230, 230))
    sheet.save(OUT / "sheet.png")


def main():
    compile_tool()
    OUT.mkdir(parents=True, exist_ok=True)
    images = []
    for steps in SCENARIOS:
        subprocess.run([str(TOOL), str(OUT), f"font:{FONT}", *steps], check=True)
        for step in steps:
            if step.startswith("shot:"):
                name = step[5:]
                images.append((name, to_png(OUT / f"{name}.raw", OUT / f"{name}.png")))
    contact_sheet(images)
    print(f"{len(images)} screenshots in {OUT}")


if __name__ == "__main__":
    main()
