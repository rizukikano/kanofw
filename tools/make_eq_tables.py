"""Generates src/media/eq_tables.c: biquad coefficients (Q28) for every EQ preset at every output
sample rate, from the RBJ audio EQ cookbook formulas.

    python tools/make_eq_tables.py
"""
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "src" / "media" / "eq_tables.c"
RATES = [44100, 48000, 88200, 96000, 176400, 192000]
BANDS = 3
SCALE = 1 << 28
PRESETS = [
    ("Off", []),
    ("Bass boost", [("low", 100, 6.0, 0.707)]),
    ("Treble boost", [("high", 8000, 5.0, 0.707)]),
    ("Vocal", [("low", 150, -2.0, 0.707), ("peak", 2500, 4.0, 1.0)]),
    ("V-shape", [("low", 80, 5.0, 0.707), ("peak", 1000, -2.0, 0.8), ("high", 10000, 4.0, 0.707)]),
]


def biquad(kind, frequency, gain_db, q, rate):
    a = 10 ** (gain_db / 40)
    w0 = 2 * math.pi * frequency / rate
    cos_w, sin_w = math.cos(w0), math.sin(w0)
    alpha = sin_w / (2 * q)
    if kind == "peak":
        b = [1 + alpha * a, -2 * cos_w, 1 - alpha * a]
        den = [1 + alpha / a, -2 * cos_w, 1 - alpha / a]
    else:
        root = 2 * math.sqrt(a) * alpha
        sign = 1 if kind == "low" else -1
        b = [a * ((a + 1) - sign * (a - 1) * cos_w + root),
             sign * 2 * a * ((a - 1) - sign * (a + 1) * cos_w),
             a * ((a + 1) - sign * (a - 1) * cos_w - root)]
        den = [(a + 1) + sign * (a - 1) * cos_w + root,
               -sign * 2 * ((a - 1) + sign * (a + 1) * cos_w),
               (a + 1) + sign * (a - 1) * cos_w - root]
    return [b[0] / den[0], b[1] / den[0], b[2] / den[0], den[1] / den[0], den[2] / den[0]]


def response_db(sections, frequency, rate):
    z = complex(math.cos(2 * math.pi * frequency / rate), -math.sin(2 * math.pi * frequency / rate))
    total = 1
    for b0, b1, b2, a1, a2 in sections:
        total *= (b0 + b1 * z + b2 * z * z) / (1 + a1 * z + a2 * z * z)
    return 20 * math.log10(abs(total))


def peak_gain_db(bands, rate):
    sections = [biquad(*band, rate) for band in bands]
    return max(response_db(sections, f, rate) for f in
               [20 * 1.02 ** step for step in range(int(math.log(20000 / 20, 1.02)))])


def main():
    lines = ['#include "eq_tables.h"', "",
             "const char *const EQ_PRESET_NAMES[EQ_PRESETS] = {" +
             ", ".join(f'"{name}"' for name, _ in PRESETS) + "};", "",
             "const uint32_t EQ_RATES[EQ_RATE_COUNT] = {" + ", ".join(map(str, RATES)) + "};", "",
             "const EqPreset EQ_TABLE[EQ_PRESETS][EQ_RATE_COUNT] = {"]
    for name, bands in PRESETS:
        lines.append("    {")
        for rate in RATES:
            headroom = max(0.0, peak_gain_db(bands, rate)) if bands else 0.0
            pregain = round(10 ** (-headroom / 20) * SCALE)
            rows = []
            for band in bands:
                coefficients = biquad(*band, rate)
                assert all(abs(c) < 8 for c in coefficients)
                rows.append("{" + ", ".join(str(round(c * SCALE)) for c in coefficients) + "}")
            lines.append(f"        {{{len(bands)}, {pregain}, {{{', '.join(rows) if rows else '{0}'}}}}},")
        lines.append("    },")
    lines.append("};")
    OUTPUT.write_text("\n".join(lines) + "\n", encoding="ascii", newline="\n")
    print(OUTPUT)


if __name__ == "__main__":
    main()
