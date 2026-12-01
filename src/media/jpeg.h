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

typedef struct JpegOutput {
    uint16_t *pixels;
    int max_side;
    int side;
    bool (*keep_going)(void *context);
    void *context;
} JpegOutput;

JpegResult jpeg_decode_square(const ByteSource *source, uint32_t offset, uint32_t length,
                              JpegOutput *output);
