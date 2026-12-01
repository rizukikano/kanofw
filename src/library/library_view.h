#pragma once

#include <stdbool.h>

#include "fat.h"
#include "index.h"
#include "library_file.h"

typedef enum LibrarySaved {
    LIBRARY_NO_FILE,
    LIBRARY_LOADED,
    LIBRARY_STORED,
    LIBRARY_STORE_FAILED
} LibrarySaved;

typedef struct LibraryLoad {
    bool memory_ok;
    bool truncated;
    int tracks;
    LibrarySaved saved;
} LibraryLoad;

void library_view_force_rescan(void);
uint32_t library_view_memory_needed(void);
void library_view_set_memory(void *memory, uint32_t bytes);
void library_view_set_scratch(void *memory, uint32_t bytes);
const LibraryIndex *library_view_index(void);
uint8_t *library_view_spare(uint32_t *bytes);
Fat *library_view_fat(void);
LibraryLoad library_view_load(Fat *fat, const LibraryDevice *saved, IndexProgress progress,
                              void *context);
