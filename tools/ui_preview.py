"""Render the UI on the PC through scripted key presses and save PNG screenshots.

    ..\\toolchains\\.venv\\Scripts\\python.exe tools\\ui_preview.py

Steps: w:N (wheel), spin:N (wheel, 30 ms apart), ok, back (double press), hold, vol:N, volhold:N
(volume key held), lock, t:MS (wait), shot:NAME. volume:N, row:N and position:S fail unless the
volume, the highlighted row or the playing position in whole seconds is that value.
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
    ["ok", "shot:02_home_artists", "ok", "shot:03_home_genres", "ok", "shot:04_home_recent", "ok", "shot:05_home_favorites", "ok", "shot:06_home_loop"],
    ["w:1", "ok", "shot:07_album", "w:3", "ok", "shot:08_album_playing", "back", "shot:09_home_playing"],
    ["w:1", "ok", "w:1", "ok", "shot:10_album_liked", "back", "back", "ok", "ok", "ok", "ok", "shot:11_favorites"],
    ["ok", "w:1", "ok", "shot:12_artist", "w:1", "ok", "shot:13_artist_album"],
    ["ok", "ok", "w:1", "ok", "shot:14_genre"],
    ["back", "w:1", "ok", "shot:15_all_songs"],
    ["back", "w:2", "ok", "shot:16_playlists", "ok", "shot:17_playlist"],
    ["w:3", "back", "shot:18_back_to_pill", "back", "shot:19_nav_focus"],
    ["w:1", "ok", "w:2", "ok", "hold", "t:20000", "shot:20_player", "back", "shot:21_player_menu", "w:2", "ok", "shot:22_menu_repeat", "hold", "shot:58_back_to_player"],
    ["w:2", "ok", "w:2", "ok", "hold", "shot:63_player_mp3", "ok", "shot:64_player_paused"],
    ["w:1", "ok", "w:2", "ok", "hold", "back", "ok", "shot:23_liked_toast", "hold", "shot:65_player_liked"],
    ["w:1", "ok", "w:2", "ok", "hold", "vol:3", "volume:15", "shot:24_player_volume", "volhold:-1", "shot:66_player_next",
     "t:3000", "w:3", "position:4", "shot:80_player_seek_marker", "t:400", "position:13", "shot:81_player_seeked",
     "w:2", "w:-1", "t:1000", "position:16", "w:1", "t:1000", "position:17"],
    ["w:1", "ok", "w:2", "ok", "vol:3", "shot:67_list_volume"],
    ["w:1", "ok", "w:2", "ok", "hold", "back", "w:3", "ok", "shot:59_up_next", "w:2", "hold", "shot:60_up_next_removed", "t:2500", "ok", "shot:61_up_next_jumped", "hold", "shot:62_back_to_menu"],
    ["w:1", "spin:4", "spin:4", "spin:3", "t:400", "shot:43_fast_spin", "hold", "w:-9", "w:-1", "shot:44_back_at_pill"],
    ["hold", "shot:45_picker", "w:3", "shot:47_picker_moved", "ok", "shot:48_picker_jumped"],
    ["ok", "hold", "w:2", "shot:52_picker_artists", "back", "shot:53_picker_cancelled"],
    ["w:3", "ok", "shot:25_cjk_album", "w:3", "ok", "hold", "shot:26_cjk_player"],
    ["ok", "shot:27_cjk_artists"],
    ["back", "w:3", "ok", "shot:28_settings", "ok", "w:-4", "shot:29_settings_adjust"],
    ["back", "w:3", "ok", "w:1", "ok", "ok", "w:2", "ok", "ok", "w:5", "shot:30_equalizer", "ok", "w:-3",
     "shot:31_equalizer_q"],
    ["lock", "shot:32_lock_idle", "w:1", "w:-1", "w:1", "shot:33_lock_progress", "t:3000", "shot:36_lock_reset", "w:6", "w:-6", "w:5", "shot:37_lock_almost", "w:1", "shot:34_unlocked"],
    ["w:1", "ok", "w:2", "ok", "lock", "t:21000", "shot:46_lock_playing", "ok", "vol:2", "shot:49_lock_paused",
     "volhold:-1", "shot:76_lock_next", "volhold:1", "shot:77_lock_previous"],
    ["lock", "spin:17", "spin:1", "spin:3", "spin:-2", "spin:3", "row:0", "shot:78_unlock_wheel_ignored",
     "t:500", "w:2", "row:2", "shot:79_unlock_wheel_active"],
    ["w:3", "ok", "w:2", "ok", "lock", "shot:35_lock_cjk"],
    ["w:2", "ok", "w:2", "ok", "lock", "t:21000", "shot:75_lock_cover"],
    ["back", "w:3", "ok", "w:12", "ok", "shot:55_diagnostics", "ok", "t:2500", "shot:56_stopwatch_running", "ok", "w:1", "ok", "shot:57_stopwatch_reset"],
    ["back", "w:3", "ok", "w:10", "ok", "shot:69_wheel_speed", "w:3", "shot:66_rescan_row"],
    ["back", "w:3", "ok", "w:9", "shot:70_battery_row", "ok", "shot:71_battery_icon", "ok", "shot:72_battery_percent", "ok", "shot:73_battery_hidden", "ok", "shot:74_battery_default"],
    ["back", "w:3", "ok", "w:8", "ok", "w:1", "ok", "shot:67_button_rows"],
    ["back", "w:3", "ok", "w:1", "ok", "w:2", "ok", "w:-6", "shot:68_eq_preamp"],
    ["back", "w:3", "ok", "w:1", "ok", "w:1", "ok", "shot:52_eq_preset", "w:6", "ok", "shot:53_eq_slot_saved", "w:3", "shot:54_eq_bottom"],
    ["back", "w:3", "ok", "w:2", "ok", "shot:50_bluetooth", "w:3", "shot:51_bluetooth_devices"],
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


README_SHOTS = {"01_home": "home", "07_album": "album", "63_player_mp3": "now-playing",
                "75_lock_cover": "lock", "28_settings": "settings", "30_equalizer": "equalizer"}


def readme_shots(images):
    folder = ROOT / "assets" / "screenshots"
    folder.mkdir(parents=True, exist_ok=True)
    for name, image in images:
        if name in README_SHOTS:
            image.resize((480, 640), Image.NEAREST).save(folder / f"{README_SHOTS[name]}.png",
                                                         optimize=True)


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
    readme_shots(images)
    print(f"{len(images)} screenshots in {OUT}")


if __name__ == "__main__":
    main()
