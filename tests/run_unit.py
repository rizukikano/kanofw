"""Compile and run every tests/unit/test_*.c against its sources in src/ with zig cc.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\run_unit.py
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
UNIT = ROOT / "tests" / "unit"
BUILD = ROOT / "build" / "unit"
SOURCES = {
    "test_queue": ["ui/queue.c"],
    "test_gesture": ["ui/gesture.c"],
    "test_format": ["ui/format.c"],
    "test_sd_protocol": ["fs/sd_protocol.c"],
    "test_pcm_ring": ["media/pcm_ring.c"],
    "test_save_file": ["fs/save_file.c"],
    "test_battery": ["ui/battery.c"],
    "test_playlist": ["library/playlist.c"],
    "test_replay_gain": ["media/replay_gain.c"],
    "test_eq_presets": ["media/eq.c", "media/eq_tables.c"],
    "test_library_file": ["library/library_file.c"],
    "test_power_policy": ["ui/power_policy.c", "ui/format.c"],
    "test_usb_device": ["usb/usb_device.c"],
    "test_usb_audio": ["usb/usb_audio.c", "usb/usb_device.c"],
    "test_msc": ["usb/msc.c"],
    "test_bt_link": ["bt/bt_link.c"],
}


def main():
    BUILD.mkdir(parents=True, exist_ok=True)
    failed = []
    for test in sorted(UNIT.glob("test_*.c")):
        exe = BUILD / f"{test.stem}.exe"
        sources = [str(ROOT / "src" / name) for name in SOURCES[test.stem]]
        subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall",
                        "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-trap=all",
                        f"-I{ROOT / 'src' / 'ui'}", f"-I{ROOT / 'src' / 'fs'}", f"-I{ROOT / 'src' / 'media'}",
                        f"-I{ROOT / 'src' / 'usb'}", f"-I{ROOT / 'src' / 'library'}", f"-I{ROOT / 'src' / 'bt'}", "-o", str(exe), str(test), *sources],
                       check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        print(f"{test.stem}: {result.stdout.strip()}")
        if result.returncode != 0:
            print(result.stderr)
            failed.append(test.stem)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
