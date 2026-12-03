"""Pack the release download: out/kanofw-<name>.zip, one file holding everything needed to install.

    python tools\\release.py --version 236 --name 1.0-beta

The zip unpacks to one folder: "Install kanofw.cmd" (opens the installer window), flasher.py,
kanofw-<name>.IMG (from out/DP3_V<version>_standalone.IMG) and sdcard\\ with the card files.
Run build.py --standalone first.
"""
import argparse
import zipfile
from pathlib import Path

import flasher

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "out"
LAUNCHER = "\r\n".join([
    "@echo off",
    "cd /d \"%~dp0\"",
    "where pyw >nul 2>nul && (start \"\" pyw -3 flasher.py & exit /b 0)",
    "where pythonw >nul 2>nul && (start \"\" pythonw flasher.py & exit /b 0)",
    "echo The kanofw installer needs Python 3.8 or newer. Opening python.org...",
    "echo Install Python, then double-click \"Install kanofw.cmd\" again.",
    "start \"\" https://www.python.org/downloads/",
    "pause",
    "",
])


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--version", type=int, required=True)
    parser.add_argument("--name", required=True, help="release name, for example 1.0-beta")
    args = parser.parse_args()
    image = (OUT / f"DP3_V{args.version}_standalone.IMG").read_bytes()
    flasher.check_image(image)
    card = OUT / "sdcard"
    missing = [name for name in flasher.CARD_FILES if not (card / name).is_file()]
    if missing:
        raise SystemExit(f"{', '.join(missing)} missing from {card}; run build.py first")
    folder = f"kanofw-{args.name}"
    target = OUT / f"{folder}.zip"
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr(f"{folder}/Install kanofw.cmd", LAUNCHER)
        archive.write(ROOT / "tools" / "flasher.py", f"{folder}/flasher.py")
        archive.writestr(f"{folder}/{folder}.IMG", image)
        for name in flasher.CARD_FILES:
            archive.write(card / name, f"{folder}/sdcard/{name}")
    print(target)


if __name__ == "__main__":
    main()
