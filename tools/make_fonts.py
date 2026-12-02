"""Generate src/ui/fonts.c and src/ui/fonts.h from the TTFs in assets/fonts.

DM Sans (OFL-1.1, static cuts of the variable font at opsz 9) for text, Material Icons (Apache-2.0) for icons. Coverage is
stored as 4-bit alpha, two pixels per byte, high nibble first, one glyph per byte run.

    python tools/make_fonts.py
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets" / "fonts"
OUT = ROOT / "src" / "ui"

FONTS = [
    ("FONT_SMALL", "DMSans-Regular.ttf", 11),
    ("FONT_BODY", "DMSans-Regular.ttf", 12),
    ("FONT_LABEL", "DMSans-Medium.ttf", 12),
    ("FONT_TITLE", "DMSans-Medium.ttf", 14),
    ("FONT_HEADING", "DMSans-Bold.ttf", 17),
    ("FONT_DISPLAY", "DMSans-Bold.ttf", 20),
]
EXTRA_CODEPOINTS = [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026]
CODEPOINTS = list(range(32, 127)) + list(range(160, 256)) + EXTRA_CODEPOINTS

ICONS = [
    ("home", 24), ("explore", 24), ("library_music", 24),
    ("play_arrow", 16), ("play_arrow", 28), ("play_arrow", 32),
    ("pause", 28), ("pause", 32),
    ("skip_next", 28), ("skip_next", 32), ("skip_previous", 32),
    ("shuffle", 16), ("shuffle", 24), ("repeat", 24), ("repeat_one", 24),
    ("expand_more", 28), ("arrow_back", 24),
    ("favorite", 16), ("favorite", 24), ("favorite_border", 24),
    ("music_note", 16), ("graphic_eq", 18), ("volume_up", 20), ("history", 24),
    ("settings", 24), ("lock", 24), ("lock", 16), ("volume_up", 16), ("bluetooth", 16), ("queue_music", 24),
]


def pack_nibbles(levels):
    if len(levels) % 2:
        levels = levels + [0]
    return bytes((levels[i] << 4) | levels[i + 1] for i in range(0, len(levels), 2))


def quantize(image):
    return [(value * 15 + 127) // 255 for value in image.getdata()]


def render(font, char, pad):
    size = pad * 4
    canvas = Image.new("L", (size, size), 0)
    ImageDraw.Draw(canvas).text((pad, pad * 2), char, font=font, fill=255, anchor="ls")
    box = canvas.getbbox()
    if box is None:
        return 0, 0, 0, 0, b""
    crop = canvas.crop(box)
    return crop.width, crop.height, box[0] - pad, box[1] - pad * 2, pack_nibbles(quantize(crop))


def c_bytes(data):
    rows = [", ".join(str(b) for b in data[i:i + 20]) for i in range(0, len(data), 20)]
    return "\n".join(f"    {row}," for row in rows) if rows else "    0,"


def font_source(name, file, size):
    font = ImageFont.truetype(str(ASSETS / file), size)
    ascent, descent = font.getmetrics()
    rows, bitmaps = [], bytearray()
    for code in CODEPOINTS:
        char = chr(code)
        if code != 32 and font.getmask(char).getbbox() is None:
            char = "?"
        width, height, x, y, packed = render(font, char, size)
        rows.append(f"    {{{len(bitmaps)}, {width}, {height}, {x}, {y}, "
                    f"{round(font.getlength(char))}}},")
        bitmaps += packed
    lower = name.lower()
    return (f"static const FontGlyph {lower}_glyphs[{len(CODEPOINTS)}] = {{\n" + "\n".join(rows) +
            f"\n}};\n\nstatic const uint8_t {lower}_bitmaps[{max(len(bitmaps), 1)}] = {{\n"
            f"{c_bytes(bitmaps)}\n}};\n\nconst Font {name} = {{{lower}_glyphs, {lower}_bitmaps, "
            f"{ascent}, {descent}, {ascent + descent}}};\n"), len(bitmaps)


def icon_source(codepoints, name, size):
    font = ImageFont.truetype(str(ASSETS / "MaterialIcons-Regular.ttf"), size)
    canvas = Image.new("L", (size * 2, size * 2), 0)
    ImageDraw.Draw(canvas).text((size // 2, size // 2), chr(codepoints[name]), font=font,
                                fill=255, anchor="la")
    box = canvas.getbbox()
    crop = canvas.crop(box)
    symbol = f"ICON_{name.upper()}_{size}"
    data = pack_nibbles(quantize(crop))
    return symbol, (f"static const uint8_t {symbol.lower()}_mask[] = {{\n{c_bytes(data)}\n}};\n"
                    f"const Icon {symbol} = {{{size}, {crop.width}, {crop.height}, "
                    f"{box[0] - size // 2}, {box[1] - size // 2}, {symbol.lower()}_mask}};\n"), len(data)


def main():
    codepoints = {}
    for line in (ASSETS / "MaterialIcons-Regular.codepoints").read_text().splitlines():
        name, code = line.split()
        codepoints[name] = int(code, 16)
    header = ["#pragma once", "", "#include <stdint.h>", "", "enum {",
              f"    FONT_CODEPOINT_COUNT = {len(CODEPOINTS)}", "};", "",
              "typedef struct FontGlyph {", "    uint16_t offset;", "    uint8_t width;",
              "    uint8_t height;", "    int8_t x;", "    int8_t y;", "    uint8_t advance;",
              "} FontGlyph;", "", "typedef struct Font {", "    const FontGlyph *glyphs;",
              "    const uint8_t *bitmaps;", "    uint8_t ascent;", "    uint8_t descent;",
              "    uint8_t line_height;", "} Font;", "", "typedef struct Icon {",
              "    uint8_t size;", "    uint8_t width;", "    uint8_t height;", "    int8_t x;",
              "    int8_t y;", "    const uint8_t *mask;", "} Icon;", "",
              f"static const uint16_t FONT_EXTRA_CODEPOINTS[{len(EXTRA_CODEPOINTS)}] = {{" +
              ", ".join(f"0x{c:04X}" for c in EXTRA_CODEPOINTS) + "};", ""]
    source = ['#include "fonts.h"', ""]
    total = 0
    for name, file, size in FONTS:
        text, used = font_source(name, file, size)
        source.append(text)
        header.append(f"extern const Font {name};")
        total += used
    header.append("")
    for name, size in ICONS:
        symbol, text, used = icon_source(codepoints, name, size)
        source.append(text)
        header.append(f"extern const Icon {symbol};")
        total += used
    (OUT / "fonts.h").write_text("\n".join(header) + "\n")
    (OUT / "fonts.c").write_text("\n".join(source))
    print(f"{len(FONTS)} fonts, {len(ICONS)} icons, {total} bytes of bitmaps")


if __name__ == "__main__":
    main()
