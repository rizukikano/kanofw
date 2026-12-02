#include "save_file.h"

#include <stddef.h>
#include <string.h>

#define SAVE_MAGIC 0x5653464Eu
#define CRC_POLYNOMIAL 0xEDB88320u

enum {
    SAVE_VERSION = 1,
    NO_SLOT = -1,
    SEALED_FROM = 16
};

_Static_assert(sizeof(SavedImage) == SAVE_SLOT_SECTORS * SAVE_SECTOR_BYTES, "image fills one slot");

static uint32_t checksum(const SavedImage *image)
{
    const uint8_t *bytes = (const uint8_t *)image;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t index = SEALED_FROM; index < sizeof *image; index++) {
        crc ^= bytes[index];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ ((crc & 1u) != 0 ? CRC_POLYNOMIAL : 0);
        }
    }
    return ~crc;
}

static bool valid(const SavedImage *image)
{
    return image->magic == SAVE_MAGIC && image->version == SAVE_VERSION &&
           image->like_count <= SAVE_LEGACY_LIKES && image->crc == checksum(image);
}

static bool read_slot(SaveFile *file, int slot, SavedImage *image)
{
    uint8_t *bytes = (uint8_t *)image;
    for (int index = 0; index < SAVE_SLOT_SECTORS; index++) {
        uint32_t sector = file->sectors[slot * SAVE_SLOT_SECTORS + index];
        if (!file->device.read(file->device.context, sector, bytes + index * SAVE_SECTOR_BYTES)) {
            return false;
        }
    }
    return valid(image);
}

void save_file_init(SaveFile *file, SaveDevice device, const uint32_t sectors[SAVE_FILE_SECTORS])
{
    file->device = device;
    memcpy(file->sectors, sectors, sizeof file->sectors);
    file->sequence = 0;
    file->newest = NO_SLOT;
    file->ready = true;
}

bool save_file_load(SaveFile *file, SavedImage *image)
{
    if (!file->ready) {
        return false;
    }
    file->newest = NO_SLOT;
    file->sequence = 0;
    for (int slot = 0; slot < SAVE_SLOTS; slot++) {
        if (read_slot(file, slot, image) &&
            (file->newest == NO_SLOT || image->sequence > file->sequence)) {
            file->newest = (int8_t)slot;
            file->sequence = image->sequence;
        }
    }
    if (file->newest == NO_SLOT) {
        return false;
    }
    if (file->newest != SAVE_SLOTS - 1 && !read_slot(file, file->newest, image)) {
        return false;
    }
    if (image->like_count > SAVE_MAX_LIKES + SAVE_HISTORY) {
        memset(image->history, 0,
               offsetof(SavedImage, bluetooth_on) - offsetof(SavedImage, history));
    }
    if (image->like_count > SAVE_MAX_LIKES) {
        image->like_count = SAVE_MAX_LIKES;
    }
    return true;
}

static bool written_correctly(SaveFile *file, int slot, const SavedImage *image)
{
    const uint8_t *bytes = (const uint8_t *)image;
    uint8_t sector_bytes[SAVE_SECTOR_BYTES];
    for (int index = 0; index < SAVE_SLOT_SECTORS; index++) {
        uint32_t sector = file->sectors[slot * SAVE_SLOT_SECTORS + index];
        if (!file->device.read(file->device.context, sector, sector_bytes) ||
            memcmp(sector_bytes, bytes + index * SAVE_SECTOR_BYTES, SAVE_SECTOR_BYTES) != 0) {
            return false;
        }
        file->device.idle(file->device.context);
    }
    return true;
}

bool save_file_store(SaveFile *file, SavedImage *image)
{
    if (!file->ready || image->like_count > SAVE_MAX_LIKES) {
        return false;
    }
    int slot = file->newest == 0 ? 1 : 0;
    image->magic = SAVE_MAGIC;
    image->version = SAVE_VERSION;
    image->sequence = file->sequence + 1;
    image->crc = checksum(image);
    const uint8_t *bytes = (const uint8_t *)image;
    for (int index = 0; index < SAVE_SLOT_SECTORS; index++) {
        uint32_t sector = file->sectors[slot * SAVE_SLOT_SECTORS + index];
        if (!file->device.write(file->device.context, sector, bytes + index * SAVE_SECTOR_BYTES)) {
            return false;
        }
        file->device.idle(file->device.context);
    }
    if (!written_correctly(file, slot, image)) {
        return false;
    }
    file->newest = (int8_t)slot;
    file->sequence = image->sequence;
    return true;
}
