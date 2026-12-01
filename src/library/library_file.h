#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "index.h"

enum {
    LIBRARY_SECTOR_BYTES = 512,
    LIBRARY_FILE_BYTES = 524288
};

typedef struct LibraryDevice {
    bool (*read)(void *context, uint32_t sector, void *buffer);
    bool (*write)(void *context, uint32_t sector, const void *buffer);
    void *context;
    uint32_t sectors;
} LibraryDevice;

bool library_file_load(LibraryIndex *index, uint32_t signature, const LibraryDevice *device);
bool library_file_title(const LibraryIndex *index, const LibraryDevice *device, uint32_t title,
                        char *out, uint32_t capacity);
bool library_file_store(LibraryIndex *index, uint32_t signature, const LibraryDevice *device);
