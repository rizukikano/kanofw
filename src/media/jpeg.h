#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tags.h"

typedef enum JpegResult {
    JPEG_OK,
    JPEG_ABORTED,
    JPEG_UNSUPPORTED,
    JPEG_CORRUPT
} JpegResult;

enum {
    JPEG_MAX_SIDE = 240,
    JPEG_SCRATCH_BYTES = JPEG_MAX_SIDE * JPEG_MAX_SIDE / 2
};

typedef struct JpegOutput {
    uint16_t *pixels;
    int max_side;
    int side;
    bool (*keep_going)(void *context);
    void *context;
} JpegOutput;

uint32_t jpeg_scratch_needed(void);
void jpeg_set_scratch(void *memory, uint32_t bytes);
JpegResult jpeg_decode_square(const ByteSource *source, uint32_t offset, uint32_t length,
                              JpegOutput *output);
