#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    SAVE_SECTOR_BYTES = 512,
    SAVE_SLOT_SECTORS = 8,
    SAVE_SLOTS = 2,
    SAVE_FILE_SECTORS = SAVE_SLOT_SECTORS * SAVE_SLOTS,
    SAVE_FILE_BYTES = SAVE_FILE_SECTORS * SAVE_SECTOR_BYTES,
    SAVE_MAX_LIKES = 1016
};

typedef struct SavedImage {
    uint32_t magic;
    uint32_t version;
    uint32_t sequence;
    uint32_t crc;
    uint8_t volume;
    uint8_t repeat;
    uint8_t shuffle;
    uint8_t brightness;
    uint32_t resume_id;
    uint32_t resume_ms;
    uint16_t like_count;
    uint8_t eq_preset;
    uint8_t spare;
    uint32_t likes[SAVE_MAX_LIKES];
} SavedImage;

typedef struct SaveDevice {
    bool (*read)(void *context, uint32_t sector, void *buffer);
    bool (*write)(void *context, uint32_t sector, const void *buffer);
    void (*idle)(void *context);
    void *context;
} SaveDevice;

typedef struct SaveFile {
    SaveDevice device;
    uint32_t sectors[SAVE_FILE_SECTORS];
    uint32_t sequence;
    int8_t newest;
    bool ready;
} SaveFile;

void save_file_init(SaveFile *file, SaveDevice device, const uint32_t sectors[SAVE_FILE_SECTORS]);
bool save_file_load(SaveFile *file, SavedImage *image);
bool save_file_store(SaveFile *file, SavedImage *image);
