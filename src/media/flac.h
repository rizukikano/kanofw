#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tags.h"

#ifndef FLAC_INPUT_SIZE
#define FLAC_INPUT_SIZE 4096
#endif

enum {
    FLAC_INPUT_BYTES = FLAC_INPUT_SIZE,
    FLAC_SECTOR_BYTES = 512,
    FLAC_MAX_BLOCK = 4608,
    FLAC_END = 0,
    FLAC_ERROR = -1
};

typedef struct FlacStream {
    const ByteSource *source;
    uint32_t position;
    uint32_t audio_offset;
    uint8_t input[FLAC_INPUT_BYTES];
    uint32_t input_length;
    uint32_t input_position;
    uint32_t cache;
    int cache_bits;
    uint16_t crc;
    bool failed;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bits;
    uint16_t max_block;
    uint64_t total_samples;
} FlacStream;

bool flac_open(FlacStream *stream, const ByteSource *source);
void flac_seek_bytes(FlacStream *stream, uint32_t offset);
int flac_read_block(FlacStream *stream, int32_t *left, int32_t *right, int capacity);
