"""Host tests for src/media/jpeg.c against Pillow's decoder.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_jpeg.py
"""
import io
import random
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build" / "jpeg_tool.exe"
OK, ABORTED, UNSUPPORTED, CORRUPT = 0, 1, 2, 3


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "jpeg_tool.c"),
                    str(ROOT / "src" / "media" / "jpeg.c"),
                    str(ROOT / "src" / "media" / "jpeg_tables.c")], check=True)


def artwork(width, height, seed=1):
    generator = random.Random(seed)
    image = Image.new("RGB", (width, height))
    draw = ImageDraw.Draw(image)
    for y in range(height):
        shade = 255 * y // max(1, height - 1)
        draw.line([(0, y), (width, y)], fill=(shade, 255 - shade // 2, 80 + shade // 3))
    for _ in range(12):
        x, y = generator.randrange(width), generator.randrange(height)
        radius = generator.randrange(max(4, min(width, height) // 3)) + 2
        color = tuple(generator.randrange(256) for _ in range(3))
        draw.ellipse([x - radius, y - radius, x + radius, y + radius], fill=color)
    return image.filter(ImageFilter.GaussianBlur(max(1.0, min(width, height) / 60)))


def encode(image, **options):
    buffer = io.BytesIO()
    image.save(buffer, "JPEG", **{"quality": 90, **options})
    return buffer.getvalue()


def expected(data, max_side):
    image = Image.open(io.BytesIO(data)).convert("RGB")
    shortest = min(image.size)
    scale = 8
    while scale > 1 and shortest // scale < max_side:
        scale //= 2
    if scale > 1:
        image = image.reduce(scale)
    crop = min(image.size)
    left, top = (image.width - crop) // 2, (image.height - crop) // 2
    side = min(crop, max_side)
    source = [(index * crop + crop // 2) // side for index in range(side)]
    pixels = image.load()
    return side, [[pixels[left + x, top + y] for x in source] for y in source]


class JpegTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.counter = 0

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def path_for(self, data):
        type(self).counter += 1
        path = Path(self.directory.name) / f"image{self.counter}.jpg"
        path.write_bytes(data)
        return path

    def decode(self, data, max_side, rows=None):
        arguments = [str(TOOL), str(max_side), str(self.path_for(data))]
        if rows is not None:
            arguments.append(str(rows))
        result = subprocess.run(arguments, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        status, side = result.stdout[0], result.stdout[1]
        raw = struct.unpack(f"<{side * side}H", result.stdout[2:2 + 2 * side * side])
        rgb = [((p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31)
               for p in raw]
        return status, side, rgb

    def assert_matches_pillow(self, data, max_side, mean_limit=1.0, worst_share=0.01):
        """Errors are counted beyond the RGB565 rounding step (8 for red/blue, 4 for green)."""
        status, side, actual = self.decode(data, max_side)
        self.assertEqual(status, OK)
        expected_side, reference = expected(data, max_side)
        self.assertEqual(side, expected_side)
        errors = []
        for y in range(side):
            for x in range(side):
                wanted = reference[y][x]
                got = actual[y * side + x]
                errors.append(max(max(0, abs(got[c] - wanted[c]) - (4 if c == 1 else 8))
                                  for c in range(3)))
        self.assertLess(sum(errors) / len(errors), mean_limit)
        self.assertLess(sum(1 for e in errors if e > 20) / len(errors), worst_share)

    def test_full_scale_for_every_chroma_layout(self):
        image = artwork(120, 120)
        for subsampling in (0, 1, 2):
            with self.subTest(subsampling=subsampling):
                self.assert_matches_pillow(encode(image, subsampling=subsampling), 112,
                                           mean_limit=1.0 if subsampling == 0 else 1.5)

    def test_each_reduction_factor(self):
        for size in (230, 470, 1000):
            with self.subTest(size=size):
                self.assert_matches_pillow(encode(artwork(size, size)), 112)

    def test_sizes_that_are_not_multiples_of_the_block_and_not_square(self):
        for width, height in ((301, 203), (97, 250), (641, 479)):
            with self.subTest(width=width, height=height):
                self.assert_matches_pillow(encode(artwork(width, height)), 112, mean_limit=1.5,
                                           worst_share=0.03)

    def test_image_smaller_than_one_block_group(self):
        for subsampling in (0, 1, 2):
            with self.subTest(subsampling=subsampling):
                data = encode(artwork(17, 9), subsampling=subsampling)
                status, side, _ = self.decode(data, 112)
                self.assertEqual((status, side), (OK, 9))
        self.assert_matches_pillow(encode(artwork(17, 9), subsampling=0), 112)

    def test_small_image_keeps_its_own_size(self):
        status, side, _ = self.decode(encode(artwork(40, 60)), 112)
        self.assertEqual((status, side), (OK, 40))

    def test_largest_target_of_240(self):
        self.assert_matches_pillow(encode(artwork(700, 700), subsampling=0), 240)
        status, side, _ = self.decode(encode(artwork(1500, 1200)), 240)
        self.assertEqual((status, side), (OK, 240))
        status, side, _ = self.decode(encode(artwork(1500, 1200)), 241)
        self.assertNotEqual(status, OK)

    def test_small_thumbnail_target(self):
        self.assert_matches_pillow(encode(artwork(600, 600), subsampling=0), 52)
        self.assert_matches_pillow(encode(artwork(600, 600), subsampling=2), 52, mean_limit=2.5,
                                   worst_share=0.03)

    def test_grayscale(self):
        self.assert_matches_pillow(encode(artwork(200, 200).convert("L")), 112)

    def test_restart_intervals(self):
        data = encode(artwork(320, 320), restart_marker_blocks=7)
        self.assertIn(b"\xff\xdd", data)
        self.assert_matches_pillow(data, 112)

    def test_optimized_huffman_tables_and_low_quality(self):
        self.assert_matches_pillow(encode(artwork(300, 300), optimize=True, quality=35), 112,
                                   mean_limit=1.5)

    def test_progressive_matches_the_full_decode_at_every_reduction(self):
        for size, subsampling in ((200, 0), (300, 2), (470, 1), (600, 2), (1000, 2), (1500, 0)):
            with self.subTest(size=size, subsampling=subsampling):
                data = encode(artwork(size, size), progressive=True, subsampling=subsampling)
                self.assert_matches_pillow(data, 160, mean_limit=2.5, worst_share=0.04)

    def test_progressive_small_slot_and_odd_sizes(self):
        for width, height in ((641, 479), (333, 500), (97, 250)):
            with self.subTest(width=width, height=height):
                data = encode(artwork(width, height), progressive=True)
                self.assert_matches_pillow(data, 104, mean_limit=3.0, worst_share=0.06)

    def test_progressive_grayscale(self):
        data = encode(artwork(500, 500).convert("L"), progressive=True)
        self.assert_matches_pillow(data, 160, mean_limit=2.5, worst_share=0.04)

    def test_progressive_at_low_quality_stays_recognisable(self):
        data = encode(artwork(600, 600), progressive=True, quality=50)
        self.assert_matches_pillow(data, 160, mean_limit=6.0, worst_share=0.15)

    def test_progressive_is_much_sharper_than_one_eighth_size(self):
        image = artwork(600, 600)
        draw = ImageDraw.Draw(image)
        for offset in range(0, 600, 12):
            draw.line([(offset, 0), (offset, 599)], fill=(255, 255, 255), width=4)
        data = encode(image, progressive=True, subsampling=0)
        status, side, actual = self.decode(data, 160)
        self.assertEqual((status, side), (OK, 160))
        row = [actual[80 * side + x][1] for x in range(side)]
        swings = sum(1 for a, b in zip(row, row[1:]) if abs(a - b) > 60)
        self.assertGreater(swings, 40)

    def test_progressive_truncated_after_the_first_scan_still_decodes(self):
        data = encode(artwork(640, 640), progressive=True)
        scans = [index for index in range(len(data) - 1) if data[index] == 0xFF and data[index + 1] == 0xDA]
        self.assertGreater(len(scans), 2)
        status, side, _ = self.decode(data[:scans[1]], 104)
        self.assertEqual((status, side), (OK, 104))
        status, side, _ = self.decode(data[:scans[3] + 40], 104)
        self.assertEqual((status, side), (OK, 104))

    def test_progressive_decoding_can_be_aborted(self):
        status, _, _ = self.decode(encode(artwork(400, 400), progressive=True), 112, rows=3)
        self.assertEqual(status, ABORTED)

    def test_not_a_jpeg_is_rejected(self):
        status, _, _ = self.decode(b"\x89PNG\r\n\x1a\n" + bytes(100), 112)
        self.assertEqual(status, UNSUPPORTED)

    def test_decoding_can_be_aborted_between_rows(self):
        status, _, _ = self.decode(encode(artwork(400, 400)), 112, rows=3)
        self.assertEqual(status, ABORTED)

    def test_truncated_and_corrupted_files_stay_in_bounds(self):
        generator = random.Random(5)
        variants = []
        for options in ({}, {"subsampling": 0}, {"restart_marker_blocks": 5},
                        {"progressive": True}, {"progressive": True, "subsampling": 0},
                        {"progressive": True, "restart_marker_blocks": 3}):
            data = encode(artwork(200, 160), **options)
            for cut in [2, 4, 20, 100, len(data) // 2, len(data) - 2] + \
                    [generator.randrange(len(data)) for _ in range(20)]:
                variants.append(data[:cut])
            for _ in range(120):
                damaged = bytearray(data)
                for _ in range(generator.randrange(1, 6)):
                    damaged[generator.randrange(len(damaged))] = generator.randrange(256)
                variants.append(bytes(damaged))
        paths = [str(self.path_for(variant)) for variant in variants]
        for start in range(0, len(paths), 100):
            result = subprocess.run([str(TOOL), "fuzz", *paths[start:start + 100]],
                                    capture_output=True)
            self.assertEqual(result.returncode, 0,
                             result.stderr.decode(errors="replace")[:1500])


if __name__ == "__main__":
    unittest.main()
