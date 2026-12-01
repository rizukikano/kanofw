#pragma once

#include <stdbool.h>

#include "fat.h"
#include "index.h"

typedef struct LibraryLoad {
    bool memory_ok;
    bool truncated;
    int tracks;
} LibraryLoad;

uint32_t library_view_memory_needed(void);
void library_view_set_memory(void *memory, uint32_t bytes);
const LibraryIndex *library_view_index(void);
uint8_t *library_view_spare(uint32_t *bytes);
Fat *library_view_fat(void);
LibraryLoad library_view_load(Fat *fat, IndexProgress progress, void *context);
