#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tags.h"

enum {
    WAV_INPUT_BYTES = 4096,
    WAV_END = 0
};

typedef struct WavStream {
    const ByteSource *source;
    uint32_t data_offset;
    uint32_t data_bytes;
    uint32_t position;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bits;
    uint8_t frame_bytes;
    uint8_t input[WAV_INPUT_BYTES];
} WavStream;

bool wav_open(WavStream *stream, const ByteSource *source);
void wav_seek_bytes(WavStream *stream, uint32_t offset);
uint32_t wav_total_frames(const WavStream *stream);
int wav_read_block(WavStream *stream, int32_t *left, int32_t *right, int capacity);
