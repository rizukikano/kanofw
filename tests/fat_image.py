"""Build FAT16 and FAT32 test images from a directory tree.

A tree maps names to bytes (a file) or to another tree (a directory).
"""
import random
import struct

SECTOR = 512
ATTR_DIRECTORY = 0x10
ATTR_VOLUME_ID = 0x08
ATTR_LONG_NAME = 0x0F


def short_checksum(name11):
    total = 0
    for byte in name11:
        total = (((total & 1) << 7) + (total >> 1) + byte) & 0xFF
    return total


def split_name(name):
    base, dot, extension = name.rpartition(".")
    return (base, extension) if dot and base else (name, "")


def fits_short_form(name):
    base, extension = split_name(name)
    allowed = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-$~!#%&")
    return (0 < len(base) <= 8 and len(extension) <= 3 and
            all(c.upper() in allowed for c in base + extension))


def pad_short(base, extension):
    return (base.upper().ljust(8) + extension.upper().ljust(3)).encode("ascii")


def case_flags(name):
    base, extension = split_name(name)
    flags = 0
    if base and base == base.lower() and base != base.upper():
        flags |= 0x08
    if extension and extension == extension.lower() and extension != extension.upper():
        flags |= 0x10
    return flags


def mixed_case(name):
    base, extension = split_name(name)
    return (base != base.lower() and base != base.upper()) or \
           (extension != extension.lower() and extension != extension.upper())


def alias_for(name, taken):
    base, extension = split_name(name)
    cleaned = "".join(c for c in base.upper() if c.isascii() and c.isalnum())[:6] or "FILE"
    for number in range(1, 1000):
        candidate = pad_short(f"{cleaned}~{number}", extension[:3])
        if candidate not in taken:
            return candidate
    raise ValueError("no alias available")


def utf16_units(name):
    encoded = name.encode("utf-16-le")
    return [int.from_bytes(encoded[i:i + 2], "little") for i in range(0, len(encoded), 2)]


def long_name_entries(name, checksum):
    encoded = name.encode("utf-16-le")
    units = [int.from_bytes(encoded[i:i + 2], "little") for i in range(0, len(encoded), 2)] + [0]
    units += [0xFFFF] * (-len(units) % 13)
    parts = [units[i:i + 13] for i in range(0, len(units), 13)]
    entries = []
    for number in range(len(parts), 0, -1):
        part = parts[number - 1]
        sequence = number | (0x40 if number == len(parts) else 0)
        entry = bytearray(32)
        entry[0] = sequence
        entry[11] = ATTR_LONG_NAME
        entry[13] = checksum
        for index, offset in enumerate((1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30)):
            struct.pack_into("<H", entry, offset, part[index])
        entries.append(bytes(entry))
    return entries


def short_entry(name11, attribute, flags, cluster, size):
    entry = bytearray(32)
    entry[:11] = name11
    entry[11] = attribute
    entry[12] = flags
    struct.pack_into("<H", entry, 20, cluster >> 16)
    struct.pack_into("<H", entry, 26, cluster & 0xFFFF)
    struct.pack_into("<I", entry, 28, size)
    return bytes(entry)


class Volume:
    def __init__(self, fat32, sectors_per_cluster, clusters, root_entries=512, seed=1):
        self.fat32 = fat32
        self.spc = sectors_per_cluster
        self.clusters = clusters
        self.reserved = 32 if fat32 else 1
        self.root_entries = 0 if fat32 else root_entries
        self.root_sectors = self.root_entries * 32 // SECTOR
        cell = 4 if fat32 else 2
        self.fat_size = -(-(clusters + 2) * cell // SECTOR)
        self.data_start = self.reserved + 2 * self.fat_size + self.root_sectors
        self.total = self.data_start + clusters * sectors_per_cluster
        self.image = bytearray(self.total * SECTOR)
        self.fat = [0] * (clusters + 2)
        self.fat[0], self.fat[1] = 0x0FFFFFF8, 0x0FFFFFFF
        self.free = list(range(2, clusters + 2))
        self.random = random.Random(seed)

    def allocate(self, count, scatter):
        if scatter:
            chosen = sorted(self.random.sample(self.free, count))
            self.random.shuffle(chosen)
        else:
            chosen = self.free[:count]
        for cluster in chosen:
            self.free.remove(cluster)
        for current, following in zip(chosen, chosen[1:]):
            self.fat[current] = following
        if chosen:
            self.fat[chosen[-1]] = 0x0FFFFFFF
        return chosen

    def write_chain(self, chain, content):
        size = self.spc * SECTOR
        for index, cluster in enumerate(chain):
            start = (self.data_start + (cluster - 2) * self.spc) * SECTOR
            piece = content[index * size:(index + 1) * size]
            self.image[start:start + len(piece)] = piece

    def store(self, content, scatter=False):
        count = -(-len(content) // (self.spc * SECTOR))
        chain = self.allocate(count, scatter)
        self.write_chain(chain, content)
        return chain[0] if chain else 0

    def directory_entries(self, tree, own_cluster, parent_cluster, scatter, deleted):
        entries = []
        if own_cluster:
            entries.append(short_entry(b".".ljust(11), ATTR_DIRECTORY, 0, own_cluster, 0))
            entries.append(short_entry(b"..".ljust(11), ATTR_DIRECTORY, 0, parent_cluster, 0))
        taken = set()
        for name, node in tree.items():
            is_directory = isinstance(node, dict)
            if is_directory:
                cluster = self.build_directory(node, parent_cluster=own_cluster, dots=True,
                                               scatter=scatter, deleted=deleted)
            else:
                cluster = self.store(node, scatter.get(name, False))
            size = 0 if is_directory else len(node)
            attribute = ATTR_DIRECTORY if is_directory else 0
            if needs_long_name(name):
                short = alias_for(name, taken)
                group = long_name_entries(name, short_checksum(short))
                group.append(short_entry(short, attribute, 0, cluster, size))
            else:
                base, extension = split_name(name)
                short = pad_short(base, extension)
                group = [short_entry(short, attribute, case_flags(name), cluster, size)]
            taken.add(short)
            if name in deleted:
                group = [bytes([0xE5]) + entry[1:] for entry in group]
            entries.extend(group)
        return entries

    def build_directory(self, tree, parent_cluster, dots, scatter, deleted, label=None):
        count = sum(group_size(name) for name in tree) + (2 if dots else 0) + (1 if label else 0)
        chain = self.allocate(-(-(count + 1) * 32 // (self.spc * SECTOR)), False)
        entries = self.directory_entries(tree, chain[0] if dots else 0, parent_cluster,
                                         scatter, deleted)
        if label:
            entries.insert(0, short_entry(pad_short(label, ""), ATTR_VOLUME_ID, 0, 0, 0))
        self.write_chain(chain, b"".join(entries))
        return chain[0]

    def build_fixed_root(self, tree, scatter, deleted, label):
        entries = self.directory_entries(tree, 0, 0, scatter, deleted)
        entries.insert(0, short_entry(pad_short(label, ""), ATTR_VOLUME_ID, 0, 0, 0))
        if len(entries) > self.root_entries:
            raise ValueError("root directory is full")
        start = (self.reserved + 2 * self.fat_size) * SECTOR
        self.image[start:start + 32 * len(entries)] = b"".join(entries)

    def boot_sector(self):
        boot = bytearray(SECTOR)
        boot[0:3] = b"\xEB\x58\x90"
        boot[3:11] = b"MSDOS5.0"
        struct.pack_into("<HBHB", boot, 0x0B, SECTOR, self.spc, self.reserved, 2)
        struct.pack_into("<H", boot, 0x11, self.root_entries)
        small = not self.fat32 and self.total < 65536
        struct.pack_into("<H", boot, 0x13, self.total if small else 0)
        boot[0x15] = 0xF8
        struct.pack_into("<H", boot, 0x16, 0 if self.fat32 else self.fat_size)
        struct.pack_into("<I", boot, 0x20, 0 if small else self.total)
        if self.fat32:
            struct.pack_into("<II", boot, 0x24, self.fat_size, 0)
            struct.pack_into("<I", boot, 0x2C, 2)
        boot[510:512] = b"\x55\xAA"
        return boot

    def write_fats(self):
        cell = "<I" if self.fat32 else "<H"
        table = b"".join(struct.pack(cell, value if self.fat32 else value & 0xFFFF)
                         for value in self.fat)
        table = table.ljust(self.fat_size * SECTOR, b"\0")
        for copy in range(2):
            start = (self.reserved + copy * self.fat_size) * SECTOR
            self.image[start:start + len(table)] = table


def group_size(name):
    return 1 if not needs_long_name(name) else -(-(len(name) + 1) // 13) + 1


def needs_long_name(name):
    return not fits_short_form(name) or mixed_case(name)


def build_image(tree, fat32=True, sectors_per_cluster=4, clusters=None, scatter=None,
                deleted=(), mbr=False, label="TESTDISK"):
    clusters = clusters or (65600 if fat32 else 5000)
    volume = Volume(fat32, sectors_per_cluster, clusters)
    scatter = scatter or {}
    if fat32:
        volume.build_directory(tree, parent_cluster=0, dots=False, scatter=scatter,
                               deleted=set(deleted), label=label.upper())
    else:
        volume.build_fixed_root(tree, scatter, set(deleted), label.upper())
    volume.write_fats()
    volume.image[:SECTOR] = volume.boot_sector()
    if not mbr:
        return bytes(volume.image)
    offset = 2048
    partition = bytearray(offset * SECTOR) + volume.image
    entry = bytearray(16)
    entry[0], entry[4] = 0x80, 0x0C if fat32 else 0x06
    struct.pack_into("<II", entry, 8, offset, volume.total)
    partition[0x1BE:0x1BE + 16] = entry
    partition[0:3] = b"\x33\xC0\x8E"
    partition[510:512] = b"\x55\xAA"
    return bytes(partition)


def exfat_entry_checksum(entries):
    data = b"".join(entries)
    total = 0
    for index, byte in enumerate(data):
        if index in (2, 3):
            continue
        total = (((total & 1) << 15) | (total >> 1)) + byte
        total &= 0xFFFF
    return total


def exfat_entry_set(name, attributes, cluster, size, contiguous):
    units = utf16_units(name)
    stream = bytearray(32)
    stream[0] = 0xC0
    stream[1] = 0x01 | (0x02 if contiguous else 0)
    stream[3] = len(units)
    struct.pack_into("<Q", stream, 8, size)
    struct.pack_into("<I", stream, 20, cluster)
    struct.pack_into("<Q", stream, 24, size)
    names = []
    for start in range(0, len(units), 15):
        entry = bytearray(32)
        entry[0] = 0xC1
        for index, unit in enumerate(units[start:start + 15]):
            struct.pack_into("<H", entry, 2 + 2 * index, unit)
        names.append(bytes(entry))
    primary = bytearray(32)
    primary[0] = 0x85
    primary[1] = 1 + len(names)
    struct.pack_into("<H", primary, 4, attributes)
    entries = [bytes(primary), bytes(stream), *names]
    struct.pack_into("<H", primary, 2, exfat_entry_checksum(entries))
    return [bytes(primary), bytes(stream), *names]


class ExfatVolume:
    def __init__(self, sectors_per_cluster, clusters, seed=1):
        self.spc = sectors_per_cluster
        self.cluster_bytes = sectors_per_cluster * SECTOR
        self.clusters = clusters
        self.fat_offset = 32
        self.fat_length = -(-(clusters + 2) * 4 // SECTOR)
        self.heap_offset = -(-(self.fat_offset + self.fat_length) // sectors_per_cluster) * \
            sectors_per_cluster
        self.total = self.heap_offset + clusters * sectors_per_cluster
        self.image = bytearray(self.total * SECTOR)
        self.fat = [0] * (clusters + 2)
        self.fat[0], self.fat[1] = 0xFFFFFFF8, 0xFFFFFFFF
        self.free = list(range(2, clusters + 2))
        self.random = random.Random(seed)

    def allocate(self, count, scatter):
        if scatter:
            chosen = sorted(self.random.sample(self.free, count))
            self.random.shuffle(chosen)
        else:
            chosen = self.free[:count]
        for cluster in chosen:
            self.free.remove(cluster)
        return chosen

    def write(self, chain, content, chained):
        for index, cluster in enumerate(chain):
            start = (self.heap_offset + (cluster - 2) * self.spc) * SECTOR
            piece = content[index * self.cluster_bytes:(index + 1) * self.cluster_bytes]
            self.image[start:start + len(piece)] = piece
        if chained:
            for current, following in zip(chain, chain[1:]):
                self.fat[current] = following
            self.fat[chain[-1]] = 0xFFFFFFFF

    def store(self, content, scatter):
        count = -(-len(content) // self.cluster_bytes)
        if count == 0:
            return 0, True
        chain = self.allocate(count, scatter)
        self.write(chain, content, scatter)
        return chain[0], not scatter

    def directory(self, tree, scatter, deleted, chained=False, extra=()):
        entries = list(extra)
        for name, node in tree.items():
            if isinstance(node, dict):
                cluster, size = self.directory(node, scatter, deleted)
                group = exfat_entry_set(name, 0x10, cluster, size, True)
            else:
                cluster, contiguous = self.store(node, scatter.get(name, False))
                group = exfat_entry_set(name, 0x20, cluster, len(node), contiguous)
            if name in deleted:
                group = [bytes([entry[0] & 0x7F]) + entry[1:] for entry in group]
            entries.extend(group)
        content = b"".join(entries) + bytes(32)
        count = max(1, -(-len(content) // self.cluster_bytes))
        chain = self.allocate(count, False)
        self.write(chain, content.ljust(count * self.cluster_bytes, b"\0"), chained)
        return chain[0], count * self.cluster_bytes

    def boot_sector(self, root_cluster, partition_offset):
        boot = bytearray(SECTOR)
        boot[0:3] = b"\xEB\x76\x90"
        boot[3:11] = b"EXFAT   "
        struct.pack_into("<QQ", boot, 64, partition_offset, self.total)
        struct.pack_into("<IIIII", boot, 80, self.fat_offset, self.fat_length, self.heap_offset,
                         self.clusters, root_cluster)
        struct.pack_into("<IHH", boot, 100, 0x1234ABCD, 0x0100, 0)
        boot[108], boot[109], boot[110], boot[111] = 9, self.spc.bit_length() - 1, 1, 0x80
        boot[510:512] = b"\x55\xAA"
        return boot


def build_exfat_image(tree, sectors_per_cluster=8, clusters=4096, scatter=None, deleted=(),
                      mbr=False, label="TESTDISK"):
    volume = ExfatVolume(sectors_per_cluster, clusters)
    bitmap_clusters = -(-clusters // 8 // volume.cluster_bytes) or 1
    bitmap_chain = volume.allocate(bitmap_clusters, False)
    label_units = utf16_units(label)
    label_entry = bytearray(32)
    label_entry[0], label_entry[1] = 0x83, len(label_units)
    for index, unit in enumerate(label_units):
        struct.pack_into("<H", label_entry, 2 + 2 * index, unit)
    bitmap_entry = bytearray(32)
    bitmap_entry[0] = 0x81
    struct.pack_into("<IQ", bitmap_entry, 20, bitmap_chain[0], -(-clusters // 8))
    root, _ = volume.directory(tree, scatter or {}, set(deleted), chained=True,
                               extra=(bytes(label_entry), bytes(bitmap_entry)))
    table = b"".join(struct.pack("<I", value) for value in volume.fat)
    start = volume.fat_offset * SECTOR
    volume.image[start:start + len(table)] = table
    offset = 2048 if mbr else 0
    volume.image[:SECTOR] = volume.boot_sector(root, offset)
    if not mbr:
        return bytes(volume.image)
    image = bytearray(offset * SECTOR) + volume.image
    entry = bytearray(16)
    entry[0], entry[4] = 0x80, 0x07
    struct.pack_into("<II", entry, 8, offset, volume.total)
    image[0x1BE:0x1BE + 16] = entry
    image[510:512] = b"\x55\xAA"
    return bytes(image)
