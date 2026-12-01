"""Generate the SD card font file out/sdcard/extra.fnt.

It holds the characters the built-in font lacks: Latin Extended, Greek and Cyrillic from
Roboto (Apache-2.0), and kana, Han, Hangul and fullwidth forms from Noto Sans CJK JP (OFL-1.1).

File layout, little-endian:
  0   "NEOF"
  4   u8 version (1), u8 cell width, u8 cell height, u8 baseline row
  8   u32 range count, u32 glyph count
  16  ranges: u32 first code point, u32 count
  ..  glyphs in range order: u8 advance (0 = missing), then cell_w * cell_h 4-bit alpha
      values, two per byte, high nibble first

    python tools/make_extra_font.py
"""
import struct
from pathlib import Path

from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets" / "fonts"
OUTPUT = ROOT / "out" / "sdcard" / "extra.fnt"
SIZE = 13
CELL_W, CELL_H, BASELINE = 14, 16, 12
RANGES = [
    ("Roboto-Regular.ttf", 0x0100, 0x024F),
    ("Roboto-Regular.ttf", 0x0370, 0x03FF),
    ("Roboto-Regular.ttf", 0x0400, 0x04FF),
    ("NotoSansCJKjp-Regular.otf", 0x3000, 0x30FF),
    ("NotoSansCJKjp-Regular.otf", 0x3400, 0x4DBF),
    ("NotoSansCJKjp-Regular.otf", 0x4E00, 0x9FFF),
    ("NotoSansCJKjp-Regular.otf", 0xAC00, 0xD7A3),
    ("NotoSansCJKjp-Regular.otf", 0xFF00, 0xFFEF),
]


def glyph_record(font, char):
    canvas = Image.new("L", (CELL_W, CELL_H), 0)
    ImageDraw.Draw(canvas).text((0, BASELINE), char, font=font, fill=255, anchor="ls")
    levels = [(value * 15 + 127) // 255 for value in canvas.getdata()]
    packed = bytes((levels[i] << 4) | levels[i + 1] for i in range(0, len(levels), 2))
    advance = max(1, min(CELL_W, round(font.getlength(char))))
    return bytes([advance]) + packed


def main():
    record_size = 1 + CELL_W * CELL_H // 2
    missing = bytes(record_size)
    fonts, cmaps = {}, {}
    body = bytearray()
    total = present = 0
    for file, first, last in RANGES:
        if file not in fonts:
            fonts[file] = ImageFont.truetype(str(ASSETS / file), SIZE)
            cmaps[file] = TTFont(str(ASSETS / file)).getBestCmap()
        for code in range(first, last + 1):
            total += 1
            if code in cmaps[file]:
                present += 1
                body += glyph_record(fonts[file], chr(code))
            else:
                body += missing
    header = b"NEOF" + bytes([1, CELL_W, CELL_H, BASELINE]) + struct.pack("<II", len(RANGES), total)
    for _, first, last in RANGES:
        header += struct.pack("<II", first, last - first + 1)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_bytes(header + body)
    print(f"{OUTPUT}: {present} of {total} glyphs, {len(header) + len(body)} bytes")


if __name__ == "__main__":
    main()
