#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    SAVE_SECTOR_BYTES = 512,
    SAVE_SLOT_SECTORS = 8,
    SAVE_SLOTS = 2,
    SAVE_FILE_SECTORS = SAVE_SLOT_SECTORS * SAVE_SLOTS,
    SAVE_FILE_BYTES = SAVE_FILE_SECTORS * SAVE_SECTOR_BYTES,
    SAVE_LEGACY_LIKES = 960,
    SAVE_HISTORY = 32,
    SAVE_MAX_LIKES = 930 - SAVE_HISTORY,
    SAVE_PRESETS = 3,
    SAVE_PRESET_BYTES = 16,
    SAVE_LOW_BANDS = 5,
    SAVE_PRESET_SPARE = (SAVE_LEGACY_LIKES - SAVE_MAX_LIKES - SAVE_HISTORY) * 4 -
                        2 * SAVE_PRESETS * SAVE_PRESET_BYTES - SAVE_LOW_BANDS * 3 - 4,
    SAVE_MAX_DEVICES = 6,
    SAVE_ADDRESS_BYTES = 6,
    SAVE_NAME_BYTES = 24
};

typedef struct SavedDevice {
    uint8_t address[SAVE_ADDRESS_BYTES];
    char name[SAVE_NAME_BYTES];
} SavedDevice;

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
    uint32_t history[SAVE_HISTORY];
    uint8_t presets[SAVE_PRESETS][SAVE_PRESET_BYTES];
    uint8_t presets_high[SAVE_PRESETS][SAVE_PRESET_BYTES];
    uint8_t eq_bands_high[SAVE_LOW_BANDS][3];
    uint8_t eq_high_marker;
    int8_t eq_preamp;
    uint8_t history_marker;
    uint8_t history_count;
    uint8_t preset_spare[SAVE_PRESET_SPARE];
    uint8_t bluetooth_on;
    uint8_t device_count;
    uint8_t spare_words[2];
    SavedDevice devices[SAVE_MAX_DEVICES];
    uint8_t eq_marker;
    uint8_t eq_on;
    uint8_t eq_bands[SAVE_LOW_BANDS][3];
    uint8_t power_marker;
    uint8_t screen_timeout;
    uint8_t auto_off;
    uint8_t pause_on_unplug;
    uint8_t start_screen;
    uint8_t replay_mode;
    uint8_t high_gain;
    uint8_t buttons;
    uint8_t reserved[15];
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
