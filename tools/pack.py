"""Pack a firmware ELF into a Fosi DAP Neo update image.

The image is the stock container with module 0 (the main program) replaced by the
program built from this repository. The stock image is supplied by the user and is
never committed.
"""
import argparse
import datetime
import hashlib
import struct
import sys
from pathlib import Path

STOCK_SHA256 = "fcc1cd3e35b46f1f8dbcb8da39fcc5eb3f1d469cdfade5e9c6ea3bd71ac6deef"
CODE_BASE = 0x03050000
DATA_BASE = 0x03004000
DATA_LIMIT = 0x03048240
TABLE_OFFSET = 0x200
ENTRY_OFFSET = TABLE_OFFSET + 8
HEADER_SIZE = 0x200
FIRMWARE_LENGTH_OFFSET = 0x1F4
VERSION_OFFSET = 0x4
MIN_VERSION, MAX_VERSION = 138, 599
CRC_POLYNOMIAL = 0x04C10DB7
ELF_SECTION_HEADER = struct.Struct("<IIIIIIIIII")
OUTER_HEADER_SIZE = 0x1F8
HEADER_MAGIC = 0x76543210
BRAND = b"Rockchip"
SDK_TAG = b"RKnano SDK 1.0"
MODULE_ROWS = 82
ROW_SIZE = 32
FIRMWARE_ALIGNMENT = 0x4000
TRAILER_SLACK = 0x104000
TRAILER_ALIGNMENT = 0x100000
EMPTY_CODE_EXEC = 0x0307D164
EMPTY_DATA_EXEC = 0x030247C4


def build_crc_table():
    table = []
    for byte in range(256):
        value = byte << 24
        for _ in range(8):
            value = (value << 1) ^ CRC_POLYNOMIAL if value & 0x80000000 else value << 1
            value &= 0xFFFFFFFF
        table.append(value)
    return table


CRC_TABLE = build_crc_table()


def image_crc(data):
    crc = 0
    for byte in data:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ CRC_TABLE[(crc >> 24) ^ byte]
    return crc


class Section:
    def __init__(self, address, content, size):
        self.address, self.content, self.size = address, content, size


def read_elf_sections(elf):
    if elf[:4] != b"\x7fELF":
        raise ValueError("not an ELF file")
    table_offset, = struct.unpack_from("<I", elf, 0x20)
    entry_size, count, names_index = struct.unpack_from("<HHH", elf, 0x2E)
    headers = [ELF_SECTION_HEADER.unpack_from(elf, table_offset + i * entry_size)
               for i in range(count)]
    names_offset = headers[names_index][4]
    sections = {}
    for name_offset, kind, _flags, address, offset, size, *_ in headers:
        start = names_offset + name_offset
        name = elf[start:elf.index(b"\0", start)].decode()
        content = b"" if kind == 8 else elf[offset:offset + size]
        sections[name] = Section(address, content, size)
    return sections


class Image:
    def __init__(self, data):
        self.data = bytearray(data)
        if self.data[0x10:0x18] != b"Rockchip" or self.data[0x1F8:0x200] != b"RKnanoFW":
            raise ValueError("not an RKnano firmware image")
        self.load_base = self.u32(TABLE_OFFSET)

    def u32(self, offset):
        return struct.unpack_from("<I", self.data, offset)[0]

    def file_offset(self, load_address):
        return load_address - self.load_base + TABLE_OFFSET

    def module0(self):
        keys = ("code_load", "code_exec", "code_len", "data_load", "data_exec", "data_len",
                "bss_exec", "bss_len")
        return dict(zip(keys, struct.unpack_from("<8I", self.data, ENTRY_OFFSET)))

    def firmware_length(self):
        return self.u32(FIRMWARE_LENGTH_OFFSET)

    def header_copy_matches(self):
        length = self.firmware_length()
        return self.data[:HEADER_SIZE] == self.data[length:length + HEADER_SIZE]

    def crc_matches(self):
        return self.u32(len(self.data) - 4) == image_crc(self.data[:-4])

    def finalize(self):
        length = self.firmware_length()
        self.data[length:length + HEADER_SIZE] = self.data[:HEADER_SIZE]
        struct.pack_into("<I", self.data, len(self.data) - 4, image_crc(self.data[:-4]))


def check_template(stock):
    if hashlib.sha256(stock).hexdigest() != STOCK_SHA256:
        raise ValueError("the stock image is not DP3_V137 (SHA-256 mismatch)")
    image = Image(stock)
    if not image.header_copy_matches() or not image.crc_matches():
        raise ValueError("the stock image failed its own integrity check")
    return image


def checked_program(sections):
    code, data, bss = sections[".code"], sections[".data"], sections[".bss"]
    if code.address != CODE_BASE or data.address != DATA_BASE:
        raise ValueError("unexpected load addresses in the ELF")
    if bss.address != DATA_BASE + data.size or bss.address + bss.size > DATA_LIMIT:
        raise ValueError(".bss must follow .data and end at or below 0x03048240")
    return code, data, bss


def replace_module0(image, sections):
    code, data, bss = checked_program(sections)
    slot = image.module0()
    if len(code.content) > slot["code_len"] or len(data.content) > slot["data_len"]:
        raise ValueError("program does not fit in stock module 0")
    for kind, content in (("code", code.content), ("data", data.content)):
        offset = image.file_offset(slot[kind + "_load"])
        image.data[offset:offset + slot[kind + "_len"]] = bytes(slot[kind + "_len"])
        image.data[offset:offset + len(content)] = content
    row = (slot["code_load"], CODE_BASE, len(code.content), slot["data_load"], DATA_BASE,
           len(data.content), bss.address, bss.size)
    struct.pack_into("<8I", image.data, ENTRY_OFFSET, *row)


def align_up(value, alignment):
    return (value + alignment - 1) // alignment * alignment


def standalone_header():
    header = bytearray(OUTER_HEADER_SIZE)
    struct.pack_into("<I", header, 0x0C, HEADER_MAGIC)
    header[0x10:0x10 + len(BRAND)] = BRAND
    header[0x30:0x30 + len(SDK_TAG)] = SDK_TAG
    struct.pack_into("<I", header, 0x50, 4)
    for offset in (0x54, 0x5C, 0x64, 0x6C):
        struct.pack_into("<I", header, offset, 0x200)
    struct.pack_into("<I", header, 0x19C, 1)
    return header


def standalone_image(sections):
    code, data, bss = checked_program(sections)
    table_end = ENTRY_OFFSET + MODULE_ROWS * ROW_SIZE
    code_offset = align_up(table_end, HEADER_SIZE)
    data_offset = align_up(code_offset + len(code.content), HEADER_SIZE)
    firmware_length = align_up(data_offset + len(data.content), FIRMWARE_ALIGNMENT)
    trailer_offset = (firmware_length + TRAILER_SLACK) // TRAILER_ALIGNMENT * TRAILER_ALIGNMENT
    data_image = bytearray(trailer_offset + 4)
    data_image[:OUTER_HEADER_SIZE] = standalone_header()
    struct.pack_into("<I", data_image, FIRMWARE_LENGTH_OFFSET, firmware_length)
    data_image[0x1F8:0x200] = b"RKnanoFW"

    def load_of(offset):
        return CODE_BASE + offset - TABLE_OFFSET

    struct.pack_into("<II", data_image, TABLE_OFFSET, CODE_BASE, MODULE_ROWS)
    first = (load_of(code_offset), CODE_BASE, len(code.content), load_of(data_offset), DATA_BASE,
             len(data.content), bss.address, bss.size)
    empty = (load_of(firmware_length), EMPTY_CODE_EXEC, 0, load_of(firmware_length),
             EMPTY_DATA_EXEC, 0, EMPTY_DATA_EXEC, 0)
    for index in range(MODULE_ROWS):
        struct.pack_into("<8I", data_image, ENTRY_OFFSET + index * ROW_SIZE,
                         *(first if index == 0 else empty))
    data_image[code_offset:code_offset + len(code.content)] = code.content
    data_image[data_offset:data_offset + len(data.content)] = data.content
    return Image(data_image)


def stamp(image, version):
    today = datetime.date.today()
    struct.pack_into("<HH", image.data, 0, int(f"{today.year:04d}", 16),
                     int(f"{today.month:02d}{today.day:02d}", 16))
    struct.pack_into("<HH", image.data, VERSION_OFFSET, 0x0100, version - 100)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--elf", type=Path, required=True)
    parser.add_argument("--stock", type=Path)
    parser.add_argument("--standalone", action="store_true",
                        help="experimental: build the container without a stock image")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--version", type=int, default=MIN_VERSION)
    args = parser.parse_args()
    if not MIN_VERSION <= args.version <= MAX_VERSION:
        sys.exit(f"version must be {MIN_VERSION}..{MAX_VERSION}")
    sections = read_elf_sections(args.elf.read_bytes())
    if args.standalone:
        image = standalone_image(sections)
    elif args.stock:
        stock = args.stock.read_bytes()
        image = check_template(stock)
        replace_module0(image, sections)
    else:
        sys.exit("give --stock or --standalone")
    stamp(image, args.version)
    image.finalize()
    if not image.crc_matches() or not image.header_copy_matches():
        sys.exit("generated image failed its integrity check")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(image.data)
    slot = image.module0()
    print(f"{args.output}: {len(image.data)} bytes, code {slot['code_len']:#x}, "
          f"data {slot['data_len']:#x}, bss {slot['bss_len']:#x}")
    print(f"SHA-256 {hashlib.sha256(image.data).hexdigest()}")


if __name__ == "__main__":
    main()
