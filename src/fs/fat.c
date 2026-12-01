#include "fat.h"

#include <stddef.h>
#include <string.h>

#define NOT_LOADED 0xFFFFFFFFu
#define ATTR_LONG_NAME 0x0F
#define ATTR_VOLUME_ID 0x08
#define ATTR_DIRECTORY 0x10
#define ENTRY_SIZE 32
#define ENTRIES_PER_SECTOR (FAT_SECTOR_SIZE / ENTRY_SIZE)
#define LFN_LAST_FLAG 0x40
#define LFN_SEQUENCE_MASK 0x1F
#define LFN_CHARS_PER_ENTRY 13
#define LFN_MAX_ENTRIES 20
#define LFN_MAX_UNITS (LFN_CHARS_PER_ENTRY * LFN_MAX_ENTRIES)
#define EXFAT_FILE 0x85
#define EXFAT_STREAM 0xC0
#define EXFAT_NAME 0xC1
#define EXFAT_NO_FAT_CHAIN 0x02
#define EXFAT_NAME_UNITS 15
#define EXFAT_MAX_SECONDARY 18
#define MAX_CHAIN_STEPS 0x10000000u

typedef struct LongName {
    uint16_t units[LFN_MAX_UNITS];
    uint8_t checksum;
    uint8_t expected;
    bool valid;
} LongName;

typedef struct NameWriter {
    char *out;
    uint32_t length;
    uint16_t high_surrogate;
} NameWriter;

typedef struct ExfatSet {
    int secondary_left;
    int name_units_left;
    bool stream_seen;
    NameWriter name;
} ExfatSet;

static const uint8_t LFN_CHAR_OFFSETS[LFN_CHARS_PER_ENTRY] = {1,  3,  5,  7,  9,  14, 16,
                                                               18, 20, 22, 24, 28, 30};

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}

static uint32_t read_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 |
           (uint32_t)bytes[3] << 24;
}

static uint64_t read_u64(const uint8_t *bytes)
{
    return (uint64_t)read_u32(bytes) | (uint64_t)read_u32(bytes + 4) << 32;
}

static char lower_ascii(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

static bool names_equal(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0' && lower_ascii(*a) == lower_ascii(*b)) {
        a++;
        b++;
    }
    return *a == *b;
}

static void put_codepoint(NameWriter *writer, uint32_t codepoint)
{
    uint8_t bytes[4];
    uint32_t count = codepoint < 0x80 ? 1 : codepoint < 0x800 ? 2 : codepoint < 0x10000 ? 3 : 4;
    if (count == 1) {
        bytes[0] = (uint8_t)codepoint;
    } else {
        for (uint32_t index = count - 1; index > 0; index--) {
            bytes[index] = (uint8_t)(0x80 | (codepoint & 0x3F));
            codepoint >>= 6;
        }
        bytes[0] = (uint8_t)((0xF00u >> count) | codepoint);
    }
    if (writer->length + count >= FAT_NAME_MAX) {
        return;
    }
    for (uint32_t index = 0; index < count; index++) {
        writer->out[writer->length++] = (char)bytes[index];
    }
    writer->out[writer->length] = '\0';
}

static void put_unit(NameWriter *writer, uint16_t unit)
{
    if (unit >= 0xD800 && unit < 0xDC00) {
        writer->high_surrogate = unit;
        return;
    }
    if (unit >= 0xDC00 && unit < 0xE000 && writer->high_surrogate != 0) {
        put_codepoint(writer, 0x10000u + ((uint32_t)(writer->high_surrogate - 0xD800) << 10) +
                                  (unit - 0xDC00u));
    } else {
        put_codepoint(writer, unit >= 0xD800 && unit < 0xE000 ? 0xFFFDu : unit);
    }
    writer->high_surrogate = 0;
}

static NameWriter name_writer(char *out)
{
    out[0] = '\0';
    return (NameWriter){out, 0, 0};
}

static bool load_scratch(Fat *fat, uint32_t sector)
{
    if (fat->scratch_loaded == sector) {
        return true;
    }
    if (!fat->device.read(fat->device.context, sector, 1, fat->scratch)) {
        fat->scratch_loaded = NOT_LOADED;
        return false;
    }
    fat->scratch_loaded = sector;
    return true;
}

static uint32_t cluster_sector(const Fat *fat, uint32_t cluster)
{
    return fat->data_start + (cluster - 2) * fat->sectors_per_cluster;
}

static bool valid_cluster(const Fat *fat, uint32_t cluster)
{
    return cluster >= 2 && cluster < fat->cluster_count + 2;
}

static uint32_t chained_cluster(Fat *fat, uint32_t cluster)
{
    bool wide = fat->kind != FAT_KIND_FAT16;
    uint32_t offset = cluster * (wide ? 4u : 2u);
    uint32_t sector = fat->fat_start + offset / FAT_SECTOR_SIZE;
    if (fat->fat_sector_loaded != sector) {
        if (!fat->device.read(fat->device.context, sector, 1, fat->fat_sector)) {
            fat->fat_sector_loaded = NOT_LOADED;
            return 0;
        }
        fat->fat_sector_loaded = sector;
    }
    const uint8_t *cell = fat->fat_sector + offset % FAT_SECTOR_SIZE;
    uint32_t next = !wide ? read_u16(cell)
                    : fat->kind == FAT_KIND_FAT32 ? read_u32(cell) & 0x0FFFFFFFu
                                                  : read_u32(cell);
    return valid_cluster(fat, next) ? next : 0;
}

static uint32_t following_cluster(Fat *fat, uint32_t cluster, bool contiguous)
{
    if (!contiguous) {
        return chained_cluster(fat, cluster);
    }
    return valid_cluster(fat, cluster + 1) ? cluster + 1 : 0;
}

static bool parse_fat_boot(Fat *fat, const uint8_t *boot, uint32_t start)
{
    bool jump = boot[0] == 0xEB || boot[0] == 0xE9;
    uint32_t reserved = read_u16(boot + 0x0E);
    uint32_t fat_count = boot[0x10];
    uint32_t total = read_u16(boot + 0x13) != 0 ? read_u16(boot + 0x13) : read_u32(boot + 0x20);
    uint32_t fat_size = read_u16(boot + 0x16) != 0 ? read_u16(boot + 0x16) : read_u32(boot + 0x24);
    uint32_t root_sectors = ((uint32_t)read_u16(boot + 0x11) * ENTRY_SIZE + FAT_SECTOR_SIZE - 1) /
                            FAT_SECTOR_SIZE;
    fat->sectors_per_cluster = boot[0x0D];
    if (!jump || read_u16(boot + 0x0B) != FAT_SECTOR_SIZE || fat->sectors_per_cluster == 0 ||
        fat_count == 0 || fat_size == 0 || reserved == 0) {
        return false;
    }
    uint32_t data_offset = reserved + fat_count * fat_size + root_sectors;
    if (total <= data_offset) {
        return false;
    }
    fat->cluster_count = (total - data_offset) / fat->sectors_per_cluster;
    if (fat->cluster_count < 4085) {
        return false;
    }
    fat->kind = fat->cluster_count >= 65525 ? FAT_KIND_FAT32 : FAT_KIND_FAT16;
    fat->fat_start = start + reserved;
    fat->root_start = fat->fat_start + fat_count * fat_size;
    fat->root_sectors = root_sectors;
    fat->data_start = fat->root_start + root_sectors;
    fat->root_cluster = fat->kind == FAT_KIND_FAT32 ? read_u32(boot + 0x2C) : 0;
    return fat->kind == FAT_KIND_FAT16 || valid_cluster(fat, fat->root_cluster);
}

static bool parse_exfat_boot(Fat *fat, const uint8_t *boot, uint32_t start)
{
    if (memcmp(boot + 3, "EXFAT   ", 8) != 0 || boot[108] != 9 || boot[109] > 16) {
        return false;
    }
    fat->kind = FAT_KIND_EXFAT;
    fat->sectors_per_cluster = 1u << boot[109];
    fat->fat_start = start + read_u32(boot + 80);
    fat->data_start = start + read_u32(boot + 88);
    fat->cluster_count = read_u32(boot + 92);
    fat->root_cluster = read_u32(boot + 96);
    fat->root_start = 0;
    fat->root_sectors = 0;
    return read_u32(boot + 84) != 0 && valid_cluster(fat, fat->root_cluster);
}

static bool parse_volume(Fat *fat, uint32_t start)
{
    return parse_fat_boot(fat, fat->scratch, start) || parse_exfat_boot(fat, fat->scratch, start);
}

bool fat_mount(Fat *fat, BlockDevice device)
{
    fat->device = device;
    fat->fat_sector_loaded = NOT_LOADED;
    fat->scratch_loaded = NOT_LOADED;
    if (!load_scratch(fat, 0) || read_u16(fat->scratch + 510) != 0xAA55) {
        return false;
    }
    if (parse_volume(fat, 0)) {
        return true;
    }
    uint32_t volume_start = read_u32(fat->scratch + 0x1BE + 8);
    if (volume_start == 0 || !load_scratch(fat, volume_start)) {
        return false;
    }
    return read_u16(fat->scratch + 510) == 0xAA55 && parse_volume(fat, volume_start);
}

FatDir fat_root(const Fat *fat)
{
    return (FatDir){.cluster = fat->root_cluster, .clusters_left = MAX_CHAIN_STEPS};
}

bool fat_open_dir(const Fat *fat, const FatEntry *directory, FatDir *dir)
{
    if (!directory->is_directory) {
        return false;
    }
    if (directory->first_cluster == 0) {
        *dir = fat_root(fat);
        return true;
    }
    uint32_t cluster_bytes = fat->sectors_per_cluster * FAT_SECTOR_SIZE;
    *dir = (FatDir){.cluster = directory->first_cluster, .contiguous = directory->contiguous,
                    .clusters_left = directory->contiguous
                                         ? (directory->size + cluster_bytes - 1) / cluster_bytes
                                         : MAX_CHAIN_STEPS};
    return true;
}

static uint32_t dir_sector(const Fat *fat, const FatDir *dir)
{
    if (dir->cluster == 0) {
        return dir->sector < fat->root_sectors ? fat->root_start + dir->sector : 0;
    }
    return cluster_sector(fat, dir->cluster) + dir->sector;
}

static bool advance_sector(Fat *fat, FatDir *dir)
{
    dir->entry = 0;
    dir->sector++;
    if (dir->cluster == 0 || dir->sector < fat->sectors_per_cluster) {
        return true;
    }
    dir->sector = 0;
    if (--dir->clusters_left == 0) {
        return false;
    }
    dir->cluster = following_cluster(fat, dir->cluster, dir->contiguous);
    return dir->cluster != 0;
}

static uint8_t short_name_checksum(const uint8_t *name)
{
    uint8_t sum = 0;
    for (int index = 0; index < 11; index++) {
        sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + name[index]);
    }
    return sum;
}

static void add_long_name_part(LongName *name, const uint8_t *raw)
{
    uint8_t sequence = raw[0] & LFN_SEQUENCE_MASK;
    if ((raw[0] & LFN_LAST_FLAG) != 0) {
        memset(name->units, 0, sizeof name->units);
        name->valid = sequence >= 1 && sequence <= LFN_MAX_ENTRIES;
        name->checksum = raw[13];
    } else if (!name->valid || sequence != name->expected - 1 || raw[13] != name->checksum) {
        name->valid = false;
        return;
    }
    name->expected = sequence;
    if (!name->valid) {
        return;
    }
    for (int index = 0; index < LFN_CHARS_PER_ENTRY; index++) {
        uint16_t unit = read_u16(raw + LFN_CHAR_OFFSETS[index]);
        name->units[(sequence - 1) * LFN_CHARS_PER_ENTRY + index] = unit == 0xFFFF ? 0 : unit;
    }
}

static void copy_short_name(const uint8_t *raw, char *out)
{
    bool lower_base = (raw[12] & 0x08) != 0;
    bool lower_extension = (raw[12] & 0x10) != 0;
    int length = 0;
    for (int index = 0; index < 8 && raw[index] != ' '; index++) {
        char c = raw[index] == 0x05 ? (char)0xE5 : (char)raw[index];
        out[length++] = lower_base ? lower_ascii(c) : c;
    }
    if (raw[8] != ' ') {
        out[length++] = '.';
        for (int index = 8; index < 11 && raw[index] != ' '; index++) {
            out[length++] = lower_extension ? lower_ascii((char)raw[index]) : (char)raw[index];
        }
    }
    out[length] = '\0';
}

static void fill_fat_entry(const Fat *fat, const uint8_t *raw, const LongName *name,
                           FatEntry *entry)
{
    if (name->valid && name->expected == 1 && name->checksum == short_name_checksum(raw)) {
        NameWriter writer = name_writer(entry->name);
        for (int index = 0; index < LFN_MAX_UNITS && name->units[index] != 0; index++) {
            put_unit(&writer, name->units[index]);
        }
    } else {
        copy_short_name(raw, entry->name);
    }
    entry->size = read_u32(raw + 28);
    entry->modified = read_u32(raw + 22);
    entry->first_cluster = (uint32_t)read_u16(raw + 26) |
                           (fat->kind == FAT_KIND_FAT32 ? (uint32_t)read_u16(raw + 20) << 16 : 0);
    entry->is_directory = (raw[11] & ATTR_DIRECTORY) != 0;
    entry->contiguous = false;
}

typedef enum EntryResult {
    ENTRY_CONTINUE,
    ENTRY_FOUND,
    ENTRY_END
} EntryResult;

static EntryResult fat_entry(const Fat *fat, const uint8_t *raw, LongName *name, FatEntry *entry)
{
    if (raw[0] == 0) {
        return ENTRY_END;
    }
    if (raw[0] == 0xE5 || ((raw[11] & ATTR_VOLUME_ID) != 0 && raw[11] != ATTR_LONG_NAME)) {
        name->valid = false;
    } else if (raw[11] == ATTR_LONG_NAME) {
        add_long_name_part(name, raw);
    } else if (raw[0] == '.') {
        name->valid = false;
    } else {
        fill_fat_entry(fat, raw, name, entry);
        return ENTRY_FOUND;
    }
    return ENTRY_CONTINUE;
}

static void start_exfat_set(ExfatSet *set, const uint8_t *raw, FatEntry *entry)
{
    set->secondary_left = raw[1] >= 2 && raw[1] <= EXFAT_MAX_SECONDARY ? raw[1] : 0;
    set->stream_seen = false;
    set->name = name_writer(entry->name);
    entry->is_directory = (read_u16(raw + 4) & ATTR_DIRECTORY) != 0;
    entry->modified = read_u32(raw + 12);
}

static void read_exfat_stream(ExfatSet *set, const uint8_t *raw, FatEntry *entry)
{
    uint64_t size = read_u64(raw + 24);
    set->stream_seen = true;
    set->name_units_left = raw[3];
    entry->contiguous = (raw[1] & EXFAT_NO_FAT_CHAIN) != 0;
    entry->first_cluster = read_u32(raw + 20);
    entry->size = size > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)size;
}

static void read_exfat_name(ExfatSet *set, const uint8_t *raw)
{
    for (int index = 0; index < EXFAT_NAME_UNITS && set->name_units_left > 0; index++) {
        put_unit(&set->name, read_u16(raw + 2 + 2 * index));
        set->name_units_left--;
    }
}

static EntryResult exfat_entry(ExfatSet *set, const uint8_t *raw, FatEntry *entry)
{
    uint8_t type = raw[0];
    if (type == 0) {
        return ENTRY_END;
    }
    if (type == EXFAT_FILE) {
        start_exfat_set(set, raw, entry);
        return ENTRY_CONTINUE;
    }
    if (set->secondary_left == 0 || (type & 0xC0) != 0xC0) {
        set->secondary_left = 0;
        return ENTRY_CONTINUE;
    }
    set->secondary_left--;
    if (type == EXFAT_STREAM && !set->stream_seen) {
        read_exfat_stream(set, raw, entry);
    } else if (type == EXFAT_NAME && set->stream_seen) {
        read_exfat_name(set, raw);
    }
    bool complete = set->secondary_left == 0 && set->stream_seen && set->name.length > 0;
    return complete ? ENTRY_FOUND : ENTRY_CONTINUE;
}

bool fat_next(Fat *fat, FatDir *dir, FatEntry *entry)
{
    LongName name = {.valid = false};
    ExfatSet set = {.secondary_left = 0};
    while (!dir->finished) {
        uint32_t sector = dir_sector(fat, dir);
        if (sector == 0 || !load_scratch(fat, sector)) {
            dir->finished = true;
            return false;
        }
        while (dir->entry < ENTRIES_PER_SECTOR) {
            const uint8_t *raw = fat->scratch + dir->entry++ * ENTRY_SIZE;
            EntryResult result = fat->kind == FAT_KIND_EXFAT ? exfat_entry(&set, raw, entry)
                                                             : fat_entry(fat, raw, &name, entry);
            if (result == ENTRY_FOUND) {
                return true;
            }
            if (result == ENTRY_END) {
                dir->finished = true;
                return false;
            }
        }
        if (!advance_sector(fat, dir)) {
            dir->finished = true;
        }
    }
    return false;
}

static bool find_in_dir(Fat *fat, FatDir *dir, const char *component, FatEntry *entry)
{
    while (fat_next(fat, dir, entry)) {
        if (names_equal(entry->name, component)) {
            return true;
        }
    }
    return false;
}

static const char *next_component(const char *path, char *component)
{
    while (*path == '/') {
        path++;
    }
    int length = 0;
    while (*path != '\0' && *path != '/') {
        if (length == FAT_NAME_MAX - 1) {
            return NULL;
        }
        component[length++] = *path++;
    }
    component[length] = '\0';
    return path;
}

bool fat_find(Fat *fat, const char *path, FatEntry *entry)
{
    *entry = (FatEntry){.is_directory = true};
    char component[FAT_NAME_MAX];
    for (;;) {
        path = next_component(path, component);
        if (path == NULL) {
            return false;
        }
        if (component[0] == '\0') {
            return true;
        }
        FatDir dir;
        if (!fat_open_dir(fat, entry, &dir) || !find_in_dir(fat, &dir, component, entry)) {
            return false;
        }
    }
}

static uint32_t skip_clusters(Fat *fat, const FatEntry *file, uint32_t count)
{
    uint32_t cluster = file->first_cluster;
    if (file->contiguous) {
        return valid_cluster(fat, cluster + count) ? cluster + count : 0;
    }
    while (count-- > 0 && cluster != 0) {
        cluster = chained_cluster(fat, cluster);
    }
    return cluster;
}

void fat_detect_contiguous(Fat *fat, FatEntry *file)
{
    if (file->contiguous || file->is_directory || !valid_cluster(fat, file->first_cluster)) {
        return;
    }
    uint32_t cluster_bytes = fat->sectors_per_cluster * FAT_SECTOR_SIZE;
    uint32_t clusters = file->size / cluster_bytes + (file->size % cluster_bytes != 0 ? 1 : 0);
    uint32_t cluster = file->first_cluster;
    for (uint32_t step = 1; step < clusters; step++) {
        uint32_t next = chained_cluster(fat, cluster);
        if (next != cluster + 1) {
            return;
        }
        cluster = next;
    }
    file->contiguous = true;
}

static uint32_t read_piece(Fat *fat, uint32_t sector, uint32_t in_sector, uint32_t sectors_left,
                           uint8_t *out, uint32_t remaining)
{
    if (in_sector == 0 && remaining >= FAT_SECTOR_SIZE) {
        uint32_t sectors = remaining / FAT_SECTOR_SIZE;
        sectors = sectors < sectors_left ? sectors : sectors_left;
        return fat->device.read(fat->device.context, sector, sectors, out)
                   ? sectors * FAT_SECTOR_SIZE
                   : 0;
    }
    if (!load_scratch(fat, sector)) {
        return 0;
    }
    uint32_t step = FAT_SECTOR_SIZE - in_sector;
    step = step < remaining ? step : remaining;
    memcpy(out, fat->scratch + in_sector, step);
    return step;
}

uint32_t fat_read(Fat *fat, const FatEntry *file, uint32_t offset, void *buffer, uint32_t length)
{
    if (file->is_directory || offset >= file->size || !valid_cluster(fat, file->first_cluster)) {
        return 0;
    }
    if (length > file->size - offset) {
        length = file->size - offset;
    }
    uint32_t cluster_bytes = fat->sectors_per_cluster * FAT_SECTOR_SIZE;
    uint32_t cluster = skip_clusters(fat, file, offset / cluster_bytes);
    uint32_t in_cluster = offset % cluster_bytes;
    uint8_t *out = buffer;
    uint32_t done = 0;
    while (done < length && cluster != 0) {
        uint32_t sector_in_cluster = in_cluster / FAT_SECTOR_SIZE;
        uint32_t step = read_piece(fat, cluster_sector(fat, cluster) + sector_in_cluster,
                                   in_cluster % FAT_SECTOR_SIZE,
                                   fat->sectors_per_cluster - sector_in_cluster, out + done,
                                   length - done);
        if (step == 0) {
            return done;
        }
        done += step;
        in_cluster += step;
        if (in_cluster == cluster_bytes) {
            cluster = following_cluster(fat, cluster, file->contiguous);
            in_cluster = 0;
        }
    }
    return done;
}

bool fat_file_sector(Fat *fat, const FatEntry *file, uint32_t index, uint32_t *sector)
{
    uint32_t sectors = (file->size + FAT_SECTOR_SIZE - 1) / FAT_SECTOR_SIZE;
    if (file->is_directory || index >= sectors || !valid_cluster(fat, file->first_cluster)) {
        return false;
    }
    uint32_t cluster = skip_clusters(fat, file, index / fat->sectors_per_cluster);
    if (!valid_cluster(fat, cluster)) {
        return false;
    }
    *sector = cluster_sector(fat, cluster) + index % fat->sectors_per_cluster;
    return true;
}
