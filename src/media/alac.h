#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tags.h"

enum {
    ALAC_MAX_BLOCK = 4096,
    ALAC_WINDOW_BYTES = 2048,
    ALAC_ERROR = -1
};

typedef struct AlacDecoder {
    const ByteSource *source;
    uint32_t sample_rate;
    uint32_t frame_length;
    uint8_t channels;
    uint8_t bits;
    uint8_t rice_pb;
    uint8_t rice_mb;
    uint8_t rice_kb;
    bool failed;
    uint32_t packet_start;
    uint32_t packet_end;
    uint32_t window_start;
    uint32_t window_length;
    uint32_t window_position;
    uint32_t cache;
    int cache_bits;
    uint8_t window[ALAC_WINDOW_BYTES];
} AlacDecoder;

bool alac_configure(AlacDecoder *decoder, const ByteSource *source, const uint8_t *config,
                    uint32_t config_length);
int alac_decode_packet(AlacDecoder *decoder, uint32_t offset, uint32_t size, int32_t *left,
                       int32_t *right, int capacity);
