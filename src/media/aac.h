#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mp4.h"
#include "tags.h"

enum {
    AAC_MAX_BLOCK = 1024,
    AAC_END = 0,
    AAC_ERROR = -1,
    AAC_MAX_SFB = 51,
    AAC_MAX_WINDOWS = 8,
    AAC_FRAME_BYTES = 2048,
    AAC_FRAME_PADDING = 8,
    AAC_TNS_FILTERS = 8,
    AAC_TNS_ORDER = 12,
    AAC_MAX_PULSES = 4,
    AAC_NOISE_LINES = 128
};

typedef struct AacInfo {
    uint8_t sequence;
    uint8_t shape;
    uint8_t max_sfb;
    uint8_t group_count;
    uint8_t group_length[AAC_MAX_WINDOWS];
} AacInfo;

typedef struct AacTnsFilter {
    uint8_t window;
    uint8_t length;
    uint8_t order;
    uint8_t direction;
    uint8_t resolution;
    uint8_t compress;
    uint8_t coefficient[AAC_TNS_ORDER];
} AacTnsFilter;

typedef struct AacChannel {
    AacInfo info;
    uint8_t shape_previous;
    uint8_t pulse_count;
    uint8_t pulse_start;
    uint8_t pulse_offset[AAC_MAX_PULSES];
    uint8_t pulse_amplitude[AAC_MAX_PULSES];
    uint8_t tns_count;
    AacTnsFilter tns[AAC_TNS_FILTERS];
    uint8_t codebook[AAC_MAX_WINDOWS][AAC_MAX_SFB];
    int16_t scalefactor[AAC_MAX_WINDOWS][AAC_MAX_SFB];
    int32_t spectrum[AAC_MAX_BLOCK];
    int32_t overlap[AAC_MAX_BLOCK];
} AacChannel;

typedef struct AacStream {
    const ByteSource *source;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bits;
    uint8_t rate_index;
    uint8_t ms_present;
    bool primed;
    bool preroll;
    uint32_t next_unit;
    uint32_t noise_state;
    uint64_t ms_used[AAC_MAX_WINDOWS];
    Mp4Track track;
    AacChannel channel[2];
    int16_t noise[AAC_NOISE_LINES];
    int32_t scratch[AAC_MAX_BLOCK];
    uint8_t frame[AAC_FRAME_BYTES + AAC_FRAME_PADDING];
} AacStream;

bool aac_open(AacStream *stream, const ByteSource *source);
uint32_t aac_duration_ms(const AacStream *stream);
void aac_seek_ms(AacStream *stream, uint32_t position_ms);
int aac_read_block(AacStream *stream, int32_t *left, int32_t *right, int capacity);
