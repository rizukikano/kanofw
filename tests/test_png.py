"""Host tests for src/media/png.c: decode PNGs made by Pillow/zlib and compare every pixel with a
numpy model of the same centre-crop box filter.

    ..\\toolchains\\.venv\\Scripts\\python.exe tests\\test_png.py
"""
import io
import random
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "build" / "png_tool.exe"
OK, ABORTED, UNSUPPORTED, CORRUPT = 0, 1, 2, 3


def compile_tool():
    TOOL.parent.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "ziglang", "cc", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-fno-sanitize-trap=all", "-o", str(TOOL), str(ROOT / "tests" / "png_tool.c"),
                    str(ROOT / "src" / "media" / "png.c")], check=True)


def expected(rgb, max_side):
    height, width, _ = rgb.shape
    crop = min(width, height)
    x0, y0 = (width - crop) // 2, (height - crop) // 2
    side = min(crop, max_side)
    square = rgb[y0:y0 + crop, x0:x0 + crop].astype(np.uint64)
    index = (np.arange(crop) * side) // crop
    counts = np.bincount(index, minlength=side).astype(np.uint64)
    sums = np.zeros((side, side, 3), dtype=np.uint64)
    for row in range(crop):
        for channel in range(3):
            np.add.at(sums[index[row], :, channel], index, square[row, :, channel])
    averaged = sums // (counts[:, None, None] * counts[None, :, None])
    r, g, b = averaged[..., 0], averaged[..., 1], averaged[..., 2]
    return (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)).astype("<u2")


def photo(width, height, seed=1):
    generator = np.random.default_rng(seed)
    y, x = np.mgrid[0:height, 0:width]
    base = np.stack([x * 255 // max(width - 1, 1), y * 255 // max(height - 1, 1),
                     (x + y) * 255 // max(width + height - 2, 1)], axis=-1)
    noise = generator.integers(-12, 13, size=base.shape)
    return np.clip(base + noise, 0, 255).astype(np.uint8)


def png_bytes(image, **options):
    buffer = io.BytesIO()
    image.save(buffer, "PNG", **options)
    return buffer.getvalue()


def split_idat(data, parts):
    signature, rest = data[:8], data[8:]
    chunks = []
    while rest:
        length = struct.unpack(">I", rest[:4])[0]
        chunks.append((rest[4:8], rest[8:8 + length]))
        rest = rest[12 + length:]
    out = [signature]
    for kind, body in chunks:
        if kind == b"IDAT":
            size = max(1, len(body) // parts)
            pieces = [body[i:i + size] for i in range(0, len(body), size)] + [b""]
        else:
            pieces = [body]
        for piece in pieces:
            out.append(struct.pack(">I", len(piece)) + kind + piece +
                       struct.pack(">I", zlib.crc32(kind + piece)))
    return b"".join(out)


class PngTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compile_tool()
        cls.directory = tempfile.TemporaryDirectory()
        cls.counter = 0

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def save(self, data):
        type(self).counter += 1
        path = Path(self.directory.name) / f"image{self.counter}.png"
        path.write_bytes(data)
        return path

    def decode(self, data, max_side=160, stop_after=1 << 30):
        path = self.save(data)
        result = subprocess.run([str(TOOL), "decode", str(max_side), str(stop_after), str(path)],
                                capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        header, _, body = result.stdout.partition(b"\n")
        fields = dict(item.split("=") for item in header.decode().split())
        return int(fields["result"]), int(fields["side"]), np.frombuffer(body, dtype="<u2")

    def check(self, image, rgb, max_side=160, **options):
        data = png_bytes(image, **options)
        result, side, pixels = self.decode(data, max_side)
        self.assertEqual(result, OK)
        wanted = expected(rgb, max_side)
        self.assertEqual(side, wanted.shape[0])
        self.assertTrue(np.array_equal(pixels.reshape(side, side), wanted))
        return data

    def test_rgb_square_photo_downscaled_exactly(self):
        rgb = photo(500, 500)
        self.check(Image.fromarray(rgb, "RGB"), rgb)

    def test_every_compression_level_including_stored_blocks(self):
        rgb = photo(320, 320, seed=2)
        for level in (0, 1, 6, 9):
            with self.subTest(level=level):
                self.check(Image.fromarray(rgb, "RGB"), rgb, compress_level=level)

    def test_wide_and_tall_images_are_centre_cropped(self):
        for width, height in ((700, 300), (260, 640), (161, 700)):
            with self.subTest(size=(width, height)):
                rgb = photo(width, height, seed=3)
                self.check(Image.fromarray(rgb, "RGB"), rgb)

    def test_small_image_is_not_scaled_up(self):
        rgb = photo(90, 90, seed=4)
        data = self.check(Image.fromarray(rgb, "RGB"), rgb)
        self.assertEqual(self.decode(data)[1], 90)

    def test_smaller_target_size_for_the_thumbnail_slots(self):
        rgb = photo(400, 400, seed=5)
        self.check(Image.fromarray(rgb, "RGB"), rgb, max_side=104)

    def test_rgba_ignores_alpha_and_keeps_colour(self):
        rgb = photo(300, 300, seed=6)
        alpha = np.full((300, 300, 1), 77, dtype=np.uint8)
        self.check(Image.fromarray(np.concatenate([rgb, alpha], axis=-1), "RGBA"), rgb)

    def test_grayscale_and_gray_alpha(self):
        gray = photo(280, 280, seed=7)[..., 0]
        rgb = np.stack([gray] * 3, axis=-1)
        self.check(Image.fromarray(gray, "L"), rgb)
        self.check(Image.fromarray(np.stack([gray, np.full_like(gray, 200)], axis=-1), "LA"), rgb)

    def test_palette_image(self):
        base = Image.fromarray(photo(260, 260, seed=8), "RGB").quantize(colors=64)
        rgb = np.asarray(base.convert("RGB"))
        self.check(base, rgb)

    @staticmethod
    def handmade_png(rgb):
        height, width, _ = rgb.shape
        stride = width * 3
        raw = bytearray()
        previous = bytearray(stride)
        for row in range(height):
            line = bytearray(rgb[row].tobytes())
            kind = row % 5
            out = bytearray(stride)
            for i in range(stride):
                left = line[i - 3] if i >= 3 else 0
                up = previous[i]
                upper_left = previous[i - 3] if i >= 3 else 0
                if kind == 0:
                    guess = 0
                elif kind == 1:
                    guess = left
                elif kind == 2:
                    guess = up
                elif kind == 3:
                    guess = (left + up) // 2
                else:
                    estimate = left + up - upper_left
                    distances = [abs(estimate - left), abs(estimate - up), abs(estimate - upper_left)]
                    guess = [left, up, upper_left][distances.index(min(distances))]
                out[i] = (line[i] - guess) & 255
            raw += bytes([kind]) + out
            previous = line

        def chunk(kind, body):
            return (struct.pack(">I", len(body)) + kind + body +
                    struct.pack(">I", zlib.crc32(kind + body)))
        header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))

    def test_all_five_filter_types_decode_exactly(self):
        rgb = photo(150, 150, seed=9)
        result, side, pixels = self.decode(self.handmade_png(rgb))
        self.assertEqual(result, OK)
        self.assertTrue(np.array_equal(pixels.reshape(side, side), expected(rgb, 160)))

    def test_image_data_split_over_many_idat_chunks(self):
        rgb = photo(400, 400, seed=10)
        data = split_idat(png_bytes(Image.fromarray(rgb, "RGB")), 23)
        result, side, pixels = self.decode(data)
        self.assertEqual(result, OK)
        self.assertTrue(np.array_equal(pixels.reshape(side, side), expected(rgb, 160)))

    def test_interlaced_and_16_bit_files_are_reported_unsupported(self):
        rgb = photo(120, 120, seed=11)
        self.assertEqual(self.decode(self.make_interlaced(rgb))[0], UNSUPPORTED)
        sixteen = Image.fromarray((np.asarray(rgb[..., 0], dtype=np.uint16) * 257), "I;16")
        self.assertEqual(self.decode(png_bytes(sixteen))[0], UNSUPPORTED)

    @staticmethod
    def make_interlaced(rgb):
        data = bytearray(png_bytes(Image.fromarray(rgb, "RGB")))
        data[8 + 8 + 12] = 1
        crc = zlib.crc32(bytes(data[12:8 + 8 + 13]))
        data[8 + 8 + 13:8 + 8 + 17] = struct.pack(">I", crc)
        return bytes(data)

    def test_abort_between_rows_reports_aborted_and_a_retry_succeeds(self):
        rgb = photo(300, 300, seed=12)
        data = png_bytes(Image.fromarray(rgb, "RGB"))
        self.assertEqual(self.decode(data, stop_after=5)[0], ABORTED)
        self.assertEqual(self.decode(data)[0], OK)

    def test_truncated_files_never_report_success(self):
        data = png_bytes(Image.fromarray(photo(300, 300, seed=13), "RGB"))
        for cut in (0, 7, 8, 20, 40, len(data) // 4, len(data) // 2, len(data) - 30):
            with self.subTest(cut=cut):
                self.assertNotEqual(self.decode(data[:cut])[0], OK)

    def test_corrupted_files_never_crash_or_read_out_of_range(self):
        generator = random.Random(5)
        sources = [png_bytes(Image.fromarray(photo(180, 150, seed=s), "RGB"), compress_level=level)
                   for s, level in ((1, 0), (2, 6), (3, 9))]
        paths = []
        for round_number in range(300):
            data = bytearray(sources[round_number % 3])
            for _ in range(generator.randrange(1, 25)):
                data[generator.randrange(len(data))] = generator.randrange(256)
            paths.append(str(self.save(bytes(data))))
        for start in range(0, len(paths), 50):
            result = subprocess.run([str(TOOL), "fuzz", "160", *paths[start:start + 50]],
                                    capture_output=True)
            self.assertEqual(result.returncode, 0, result.stderr[-600:])


if __name__ == "__main__":
    unittest.main()
