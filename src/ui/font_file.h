#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef bool (*FontFileRead)(void *context, uint32_t offset, void *buffer, uint32_t length);

bool font_file_open(FontFileRead read, void *context, uint32_t size);
