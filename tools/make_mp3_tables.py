"""Generates src/media/mp3_tables.c: the constant tables of the MPEG audio layer III decoder.

The Huffman code books and the synthesis window are data from the MPEG standard. They are read
from the public-domain PDMP3 decoder (reference/pdmp3/pdmp3.c) and re-encoded in our own layout.
Everything else is computed here from the formulas in the standard.

    python tools/make_mp3_tables.py
"""
import math
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT.parent / "reference" / "pdmp3" / "pdmp3.c"
OUTPUT = ROOT / "src" / "media" / "mp3_tables.c"

LEAF = 0x8000
NO_TABLE = 0xFFFF
EXPECTED_LEAVES = {1: 4, 2: 9, 3: 9, 5: 16, 6: 16, 7: 36, 8: 36, 9: 36, 10: 64, 11: 64, 12: 64,
                   13: 256, 15: 256, 16: 256, 24: 256, 32: 16, 33: 16}
SHARED = {**{n: 16 for n in range(17, 24)}, **{n: 24 for n in range(25, 32)}}
LINBITS = [0] * 16 + [1, 2, 3, 4, 6, 8, 10, 13, 4, 5, 6, 7, 8, 9, 11, 13]

LONG_BANDS = [
    [0, 4, 8, 12, 16, 20, 24, 30, 36, 44, 52, 62, 74, 90, 110, 134, 162, 196, 238, 288, 342, 418, 576],
    [0, 4, 8, 12, 16, 20, 24, 30, 36, 42, 50, 60, 72, 88, 106, 128, 156, 190, 230, 276, 330, 384, 576],
    [0, 4, 8, 12, 16, 20, 24, 30, 36, 44, 54, 66, 82, 102, 126, 156, 194, 240, 296, 364, 448, 550, 576],
    [0, 6, 12, 18, 24, 30, 36, 44, 54, 66, 80, 96, 116, 140, 168, 200, 238, 284, 336, 396, 464, 522, 576],
    [0, 6, 12, 18, 24, 30, 36, 44, 54, 66, 80, 96, 114, 136, 162, 194, 232, 278, 332, 394, 464, 540, 576],
    [0, 6, 12, 18, 24, 30, 36, 44, 54, 66, 80, 96, 116, 140, 168, 200, 238, 284, 336, 396, 464, 522, 576],
    [0, 6, 12, 18, 24, 30, 36, 44, 54, 66, 80, 96, 116, 140, 168, 200, 238, 284, 336, 396, 464, 522, 576],
    [0, 6, 12, 18, 24, 30, 36, 44, 54, 66, 80, 96, 116, 140, 168, 200, 238, 284, 336, 396, 464, 522, 576],
    [0, 12, 24, 36, 48, 60, 72, 88, 108, 132, 160, 192, 232, 280, 336, 400, 476, 566, 568, 570, 572, 574, 576],
]
SHORT_BANDS = [
    [0, 4, 8, 12, 16, 22, 30, 40, 52, 66, 84, 106, 136, 192],
    [0, 4, 8, 12, 16, 22, 28, 38, 50, 64, 80, 100, 126, 192],
    [0, 4, 8, 12, 16, 22, 30, 42, 58, 78, 104, 138, 180, 192],
    [0, 4, 8, 12, 18, 24, 32, 42, 56, 74, 100, 132, 174, 192],
    [0, 4, 8, 12, 18, 26, 36, 48, 62, 80, 104, 136, 180, 192],
    [0, 4, 8, 12, 18, 26, 36, 48, 62, 80, 104, 134, 174, 192],
    [0, 4, 8, 12, 18, 26, 36, 48, 62, 80, 104, 134, 174, 192],
    [0, 4, 8, 12, 18, 26, 36, 48, 62, 80, 104, 134, 174, 192],
    [0, 8, 16, 24, 36, 52, 72, 96, 124, 160, 162, 164, 166, 192],
]
ALIAS = [-0.6, -0.535, -0.33, -0.185, -0.095, -0.041, -0.0142, -0.0037]


def source_trees(text):
    body = text[text.index("g_huffman_table[] = {"):]
    body = body[:body.index("};")]
    parts = re.split(r"g_huffman_table_(\d+)\[(\d+)\] = \{", body)
    trees = {}
    for number, length, chunk in zip(parts[1::3], parts[2::3], parts[3::3]):
        words = [int(word, 16) for word in re.findall(r"0x[0-9a-fA-F]+", chunk)]
        assert len(words) == int(length), (number, len(words), length)
        trees[int(number)] = words
    return trees


def codes_of(words):
    found = {}

    def walk(point, code):
        if words[point] & 0xFF00 == 0:
            found[code] = words[point]
            return
        left = point
        while words[left] >> 8 >= 250:
            left += words[left] >> 8
        walk(left + (words[left] >> 8), code + "0")
        right = point
        while words[right] & 0xFF >= 250:
            right += words[right] & 0xFF
        walk(right + (words[right] & 0xFF), code + "1")

    walk(0, "")
    return found


def pack_tree(codes):
    nodes = [0]

    def place(index, prefix):
        if prefix in codes:
            nodes[index] = LEAF | codes[prefix]
            return
        pair = len(nodes)
        nodes.extend([0, 0])
        nodes[index] = pair
        place(pair, prefix + "0")
        place(pair + 1, prefix + "1")

    place(0, "")
    return nodes


def huffman(text):
    trees = source_trees(text)
    nodes = []
    starts = [NO_TABLE] * 34
    for number in sorted(EXPECTED_LEAVES):
        codes = codes_of(trees[number])
        assert len(codes) == EXPECTED_LEAVES[number], (number, len(codes))
        assert abs(sum(2.0 ** -len(code) for code in codes) - 1.0) < 1e-12, number
        assert len(set(codes.values())) == len(codes), number
        starts[number] = len(nodes)
        nodes.extend(pack_tree(codes))
    for number, original in SHARED.items():
        starts[number] = starts[original]
    return nodes, starts


def synthesis_window(text):
    body = text[text.index("g_synth_dtbl[512] = {"):]
    body = body[body.index("{") + 1:body.index("}")]
    values = [float(word) for word in re.findall(r"-?\d+\.\d+", body)]
    assert len(values) == 512
    scaled = [value * 65536 for value in values]
    assert all(abs(value - round(value)) < 0.01 for value in scaled)
    return [round(value) for value in scaled]


def q30(value):
    return round(value * (1 << 30))


def imdct_long():
    def raw(i, k):
        return math.cos(math.pi / 72 * (2 * i + 19) * (2 * k + 1))
    for i in range(9):
        for k in range(18):
            assert abs(raw(17 - i, k) + raw(i, k)) < 1e-12
            assert abs(raw(35 - i, k) - raw(18 + i, k)) < 1e-12
    return [[q30(raw(i, k)) for k in range(18)] for i in list(range(9)) + list(range(18, 27))]


def imdct_windows():
    windows = [[0.0] * 36 for _ in range(4)]
    for i in range(36):
        windows[0][i] = math.sin(math.pi / 36 * (i + 0.5))
    for i in range(18):
        windows[1][i] = math.sin(math.pi / 36 * (i + 0.5))
        windows[3][18 + i] = math.sin(math.pi / 36 * (18 + i + 0.5))
    for i in range(18, 24):
        windows[1][i] = 1.0
    for i in range(24, 30):
        windows[1][i] = math.sin(math.pi / 12 * (i + 0.5 - 18))
    for i in range(6, 12):
        windows[3][i] = math.sin(math.pi / 12 * (i + 0.5 - 6))
    for i in range(12, 18):
        windows[3][i] = 1.0
    return [[q30(value) for value in window] for window in windows]


def imdct_short():
    return [[q30(math.sin(math.pi / 12 * (p + 0.5)) * math.cos(math.pi / 24 * (2 * p + 7) * (2 * m + 1)))
             for m in range(6)] for p in range(12)]


def intensity():
    rows = []
    for position in range(7):
        if position == 6:
            rows.append([q30(1.0), 0])
        else:
            ratio = math.tan(position * math.pi / 12)
            rows.append([q30(ratio / (1 + ratio)), q30(1 / (1 + ratio))])
    return rows


def array(kind, name, values, per_line=8):
    lines = [f"const {kind} {name} = {{"]
    for start in range(0, len(values), per_line):
        lines.append("    " + ", ".join(str(value) for value in values[start:start + per_line]) + ",")
    lines.append("};")
    return "\n".join(lines)


def matrix(kind, name, rows):
    lines = [f"const {kind} {name} = {{"]
    for row in rows:
        lines.append("    {" + ", ".join(str(value) for value in row) + "},")
    lines.append("};")
    return "\n".join(lines)


def main():
    text = SOURCE.read_text(encoding="utf-8", errors="replace")
    nodes, starts = huffman(text)
    even = [[q30(math.cos((2 * k + 1) * j * math.pi / 32)) for k in range(16)] for j in range(16)]
    odd = [[q30(math.cos((2 * k + 1) * (2 * j + 1) * math.pi / 64)) for k in range(16)] for j in range(16)]
    parts = [
        "#include \"mp3_tables.h\"",
        array("uint16_t", "MP3_HUFFMAN[]", nodes, 12),
        array("uint16_t", "MP3_HUFFMAN_START[34]", starts, 12),
        array("uint8_t", "MP3_LINBITS[32]", LINBITS, 16),
        matrix("uint16_t", "MP3_LONG_BANDS[9][23]", LONG_BANDS),
        matrix("uint8_t", "MP3_SHORT_BANDS[9][14]", SHORT_BANDS),
        array("uint32_t", "MP3_POW43[1024]", [round(n ** (4 / 3) * 65536) for n in range(1024)]),
        array("int32_t", "MP3_QUARTER[4]", [round(2 ** (n / 4) * (1 << 28)) for n in range(4)]),
        array("int32_t", "MP3_SYNTH_WINDOW[512]", synthesis_window(text)),
        matrix("int32_t", "MP3_DCT_EVEN[16][16]", even),
        matrix("int32_t", "MP3_DCT_ODD[16][16]", odd),
        matrix("int32_t", "MP3_IMDCT_LONG[18][18]", imdct_long()),
        matrix("int32_t", "MP3_IMDCT_WINDOW[4][36]", imdct_windows()),
        matrix("int32_t", "MP3_IMDCT_SHORT[12][6]", imdct_short()),
        array("int32_t", "MP3_ALIAS_CS[8]", [q30(1 / math.sqrt(1 + c * c)) for c in ALIAS]),
        array("int32_t", "MP3_ALIAS_CA[8]", [q30(c / math.sqrt(1 + c * c)) for c in ALIAS]),
        matrix("int32_t", "MP3_INTENSITY[7][2]", intensity()),
    ]
    OUTPUT.write_text("\n\n".join(parts) + "\n", encoding="ascii", newline="\n")
    print(f"{OUTPUT}: {len(nodes)} Huffman nodes")


if __name__ == "__main__":
    main()
