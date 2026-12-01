#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tags.h"

enum {
    MP3_INPUT_BYTES = 2048,
    MP3_RESERVOIR_BYTES = 2048,
    MP3_RESERVOIR_PADDING = 8,
    MP3_MAX_BLOCK = 1152,
    MP3_LINES = 576,
    MP3_SYNTHESIS_WORDS = 1024,
    MP3_END = 0,
    MP3_ERROR = -1
};

typedef struct Mp3Granule {
    uint16_t part2_3_length;
    uint16_t big_values;
    uint16_t scalefac_compress;
    uint8_t global_gain;
    uint8_t window_switching;
    uint8_t block_type;
    uint8_t mixed;
    uint8_t table_select[3];
    uint8_t subblock_gain[3];
    uint8_t region0_count;
    uint8_t region1_count;
    uint8_t preflag;
    uint8_t scalefac_scale;
    uint8_t count1_table;
} Mp3Granule;

typedef struct Mp3Channel {
    int32_t *lines;
    int32_t *overlap;
    int32_t *synthesis;
    uint8_t long_factors[23];
    uint8_t short_factors[13][3];
    uint8_t long_limits[23];
    uint8_t short_limits[13][3];
    uint16_t nonzero;
    uint8_t slot;
} Mp3Channel;

typedef struct Mp3Work {
    int32_t history[2][MP3_SYNTHESIS_WORDS];
    int32_t lines[2][MP3_LINES];
    int32_t overlap[2][MP3_LINES];
} Mp3Work;

typedef struct Mp3Stream {
    const ByteSource *source;
    uint32_t position;
    uint32_t audio_offset;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bits;
    uint8_t version;
    uint8_t band_table;
    bool locked;
    uint8_t scfsi[2];
    uint32_t input_offset;
    uint32_t input_length;
    uint32_t reservoir_length;
    Mp3Granule granules[2][2];
    Mp3Channel channel[2];
    uint8_t input[MP3_INPUT_BYTES];
    uint8_t reservoir[MP3_RESERVOIR_BYTES + MP3_RESERVOIR_PADDING];
} Mp3Stream;

bool mp3_open(Mp3Stream *stream, const ByteSource *source, Mp3Work *work);
void mp3_seek_bytes(Mp3Stream *stream, uint32_t offset);
int mp3_read_block(Mp3Stream *stream, int32_t *left, int32_t *right, int capacity);
