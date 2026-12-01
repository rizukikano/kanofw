#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tags.h"

enum {
    MP4_CONFIG_MAX = 64,
    MP4_SIZE_WINDOW_BYTES = 512,
    MP4_CHUNK_WINDOW_BYTES = 256,
    MP4_RUN_WINDOW_BYTES = 120
};

typedef enum Mp4Codec {
    MP4_CODEC_NONE,
    MP4_CODEC_AAC,
    MP4_CODEC_ALAC
} Mp4Codec;

typedef struct Mp4Window {
    uint32_t start;
    uint32_t length;
} Mp4Window;

typedef struct Mp4Track {
    const ByteSource *source;
    Mp4Codec codec;
    uint32_t sample_count;
    uint32_t timescale;
    uint64_t duration;
    uint16_t entry_channels;
    uint32_t entry_sample_rate;
    uint8_t config[MP4_CONFIG_MAX];
    uint8_t config_length;
    bool wide_offsets;
    uint32_t fixed_size;
    uint32_t sizes_offset;
    uint32_t offsets_offset;
    uint32_t chunk_count;
    uint32_t runs_offset;
    uint32_t run_count;
    bool cursor_valid;
    uint32_t cursor_index;
    uint32_t cursor_offset;
    uint32_t cursor_left;
    uint32_t cursor_chunk;
    uint32_t cursor_run;
    uint32_t run_samples;
    uint32_t next_run_chunk;
    Mp4Window size_window;
    Mp4Window chunk_window;
    Mp4Window run_window;
    uint8_t size_bytes[MP4_SIZE_WINDOW_BYTES];
    uint8_t chunk_bytes[MP4_CHUNK_WINDOW_BYTES];
    uint8_t run_bytes[MP4_RUN_WINDOW_BYTES];
} Mp4Track;

bool mp4_open(Mp4Track *track, const ByteSource *source);
bool mp4_sample(Mp4Track *track, uint32_t index, uint32_t *offset, uint32_t *size);
uint32_t mp4_duration_ms(const Mp4Track *track);
