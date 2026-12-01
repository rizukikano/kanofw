#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "jpeg.h"
#include "tags.h"

enum {
    PNG_WINDOW_BYTES = 32768,
    PNG_MAX_WIDTH = 1600
};

uint32_t png_memory_needed(void);
void png_set_memory(void *memory, uint32_t bytes);
bool png_has_signature(const ByteSource *source, uint32_t offset, uint32_t length);
JpegResult png_decode_square(const ByteSource *source, uint32_t offset, uint32_t length,
                             JpegOutput *output, uint8_t *window, uint32_t window_bytes);
