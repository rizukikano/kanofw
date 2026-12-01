"""Generates src/media/eq_tables.c: the constants the parametric EQ needs to work out its filters
on the player without floating point (sine and cosine of every band frequency at every output
rate, gain and Q factors). The filter formulas are the RBJ audio EQ cookbook ones.

    python tools/make_eq_tables.py
"""
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "src" / "media" / "eq_tables.c"
RATES = [44100, 48000, 88200, 96000, 176400, 192000]
FREQUENCIES = [20, 25, 31, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000,
               1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000]
Q_TENTHS = [5, 7, 10, 14, 20, 30, 40]
MAX_GAIN = 12
KINDS = ["low", "peak", "peak", "peak", "high"]
TRIG = 1 << 30
UNIT = 1 << 24
OUT = 1 << 28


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


def headroom_db(gains):
    positive = sorted((g for g in gains if g > 0), reverse=True)
    return positive[0] + sum(positive[1:]) / 2 if positive else 0


def table(kind, name, values, per_line=8):
    lines = [f"const {kind} {name} = {{"]
    for start in range(0, len(values), per_line):
        lines.append("    " + ", ".join(str(v) for v in values[start:start + per_line]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    gains = range(-MAX_GAIN, MAX_GAIN + 1)
    sines = [round(math.sin(2 * math.pi * f / rate) * TRIG) for rate in RATES for f in FREQUENCIES]
    versines = [round(2 * math.sin(math.pi * f / rate) ** 2 * (1 << 32))
                for rate in RATES for f in FREQUENCIES]
    parts = [
        '#include "eq_tables.h"',
        table("uint32_t", "EQ_RATES[EQ_RATE_COUNT]", RATES),
        table("uint16_t", "EQ_FREQUENCY_HZ[EQ_FREQUENCY_COUNT]", FREQUENCIES),
        table("uint8_t", "EQ_Q_TENTHS[EQ_Q_COUNT]", Q_TENTHS),
        table("int32_t", "EQ_SINE[EQ_RATE_COUNT * EQ_FREQUENCY_COUNT]", sines, 6),
        table("int64_t", "EQ_ONE_MINUS_COSINE[EQ_RATE_COUNT * EQ_FREQUENCY_COUNT]", versines, 6),
        table("int32_t", "EQ_AMPLITUDE[2 * EQ_MAX_GAIN + 1]",
              [round(10 ** (g / 40) * UNIT) for g in gains]),
        table("int32_t", "EQ_ROOT_AMPLITUDE[2 * EQ_MAX_GAIN + 1]",
              [round(10 ** (g / 80) * UNIT) for g in gains]),
        table("int32_t", "EQ_HALF_INVERSE_Q[EQ_Q_COUNT]", [round(UNIT * 5 / q) for q in Q_TENTHS]),
        table("int32_t", "EQ_ATTENUATION[EQ_MAX_HEADROOM + 1]",
              [round(10 ** (-db / 20) * OUT) for db in range(0, 37)]),
    ]
    OUTPUT.write_text("\n\n".join(parts) + "\n", encoding="ascii", newline="\n")
    print(OUTPUT)


if __name__ == "__main__":
    main()
