"""Build the firmware ELF and pack it into out/DP3_V<version>.IMG.

    python build.py --stock path/to/DP3_V137.img [--version 140]
"""
import argparse
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
TOOLCHAINS = ROOT.parent / "toolchains"
BUILD = ROOT / "build"
OUT = ROOT / "out"
SOURCE_DIRS = ["board", "bt", "fs", "library", "media", "ui", "usb"]
FLAGS = ["-std=c11", "-mcpu=cortex-m3", "-mthumb", "-Wall", "-Wextra", "-Werror",
         "-ffreestanding", "-fno-builtin", "-fno-common", "-fno-tree-loop-distribute-patterns",
         "-ffunction-sections", "-fdata-sections", "-fno-unwind-tables",
         "-fno-asynchronous-unwind-tables"]
FAST_SOURCES = {"board/lcd.c", "board/memory.c", "board/playback.c", "board/sdmmc.c",
                "media/alac.c", "media/eq.c", "media/flac.c", "media/mp3.c", "media/pcm_ring.c",
                "ui/gfx.c"}
LINK_FLAGS = ["-nostdlib", "-Wl,--gc-sections", f"-Wl,-T,{ROOT / 'link.ld'}"]


def find_gcc():
    for gcc in TOOLCHAINS.glob("xpack-arm-none-eabi-gcc-*/bin/arm-none-eabi-gcc.exe"):
        return gcc
    return Path("arm-none-eabi-gcc")


def build_core1_decoder(gcc):
    elf = BUILD / "core1_decoder.elf"
    target = OUT / "sdcard" / "kanofw.c1"
    subprocess.run([str(gcc), *FLAGS, "-O2", "-DFLAC_INPUT_SIZE=16384", "-nostdlib",
                    "-ffreestanding", "-fno-builtin",
                    "-Wl,--gc-sections", "-Wl,--no-warn-rwx-segments",
                    f"-Wl,-T,{ROOT / 'src' / 'core1' / 'decoder.ld'}",
                    f"-I{ROOT / 'src' / 'core1'}", f"-I{ROOT / 'src' / 'media'}", "-o", str(elf),
                    str(ROOT / "src" / "core1" / "decoder.c"), str(ROOT / "src" / "media" / "flac.c"),
                    "-lgcc"], check=True)
    target.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(gcc.with_name("arm-none-eabi-objcopy.exe")), "-O", "binary", str(elf),
                    str(target)], check=True)
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock", type=Path)
    parser.add_argument("--standalone", action="store_true")
    parser.add_argument("--version", type=int, default=139)
    args = parser.parse_args()
    gcc = find_gcc()
    BUILD.mkdir(exist_ok=True)
    elf = BUILD / "kanofw.elf"
    sources = sorted(path for name in SOURCE_DIRS for path in (ROOT / "src" / name).glob("*.c"))
    build_core1_decoder(gcc)
    includes = [f"-I{ROOT / 'src' / name}" for name in SOURCE_DIRS]
    includes += [f"-I{ROOT / 'src' / 'core1'}", f"-I{BUILD / 'generated'}"]
    objects = []
    for source in sources:
        name = source.relative_to(ROOT / "src").as_posix() if ROOT / "src" in source.parents \
            else source.name
        speed = "-O2" if name in FAST_SOURCES else "-Os"
        target = BUILD / "objects" / (name.replace("/", "_") + ".o")
        target.parent.mkdir(exist_ok=True)
        subprocess.run([str(gcc), *FLAGS, speed, f"-DFIRMWARE_VERSION={args.version}", *includes, "-c",
                        str(source), "-o", str(target)],
                       check=True)
        objects.append(target)
    subprocess.run([str(gcc), *FLAGS, *LINK_FLAGS, f"-Wl,-Map,{BUILD / 'kanofw.map'}",
                    "-o", str(elf), *map(str, objects), "-lgcc"], check=True)
    subprocess.run([str(gcc.with_name("arm-none-eabi-size.exe")), "-A", str(elf)], check=True)
    suffix = "_standalone" if args.standalone else ""
    image = OUT / f"DP3_V{args.version}{suffix}.IMG"
    save_file = OUT / "sdcard" / "kanofw.sav"
    if not save_file.exists():
        save_file.parent.mkdir(parents=True, exist_ok=True)
        save_file.write_bytes(bytes(8192))
    library_file = OUT / "sdcard" / "kanofw.lib"
    if not library_file.exists():
        library_file.write_bytes(bytes(524288))
    mode = ["--standalone"] if args.standalone else ["--stock", str(args.stock)]
    subprocess.run([sys.executable, str(ROOT / "tools" / "pack.py"), "--elf", str(elf), *mode,
                    "--output", str(image), "--version", str(args.version)], check=True)


if __name__ == "__main__":
    main()
