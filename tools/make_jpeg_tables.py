"""Generates src/media/jpeg_tables.c: the inverse DCT basis averaged over 8, 4, 2 and 1 samples
per block (Q14), which lets the progressive JPEG decoder add each coefficient straight into a
reduced-size picture.

    python tools/make_jpeg_tables.py
"""
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "src" / "media" / "jpeg_tables.c"


def basis(u, x):
    scale = math.sqrt(0.5) if u == 0 else 1.0
    return 0.5 * scale * math.cos((2 * x + 1) * u * math.pi / 16)


def main():
    rows = []
    for u in range(8):
        row = []
        for resolution in (1, 2, 4, 8):
            group = 8 // resolution
            for index in range(resolution):
                samples = [basis(u, index * group + inner) for inner in range(group)]
                row.append(round(sum(samples) / group * (1 << 14)))
        rows.append("    {" + ", ".join(str(value) for value in row) + "},")
    text = ('#include "jpeg_tables.h"\n\nconst int16_t JPEG_BASIS[8][15] = {\n' +
            "\n".join(rows) + "\n};\n")
    OUTPUT.write_text(text, encoding="ascii", newline="\n")
    print(OUTPUT)


if __name__ == "__main__":
    main()
