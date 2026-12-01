#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    FAT_SECTOR_SIZE = 512,
    FAT_NAME_MAX = 384
};

typedef struct BlockDevice {
    bool (*read)(void *context, uint32_t sector, uint32_t count, void *buffer);
    void *context;
} BlockDevice;

typedef enum FatKind {
    FAT_KIND_FAT16,
    FAT_KIND_FAT32,
    FAT_KIND_EXFAT
} FatKind;

typedef struct Fat {
    BlockDevice device;
    FatKind kind;
    uint32_t fat_start;
    uint32_t root_start;
    uint32_t root_sectors;
    uint32_t data_start;
    uint32_t root_cluster;
    uint32_t cluster_count;
    uint32_t sectors_per_cluster;
    uint32_t fat_sector_loaded;
    uint32_t scratch_loaded;
    uint8_t fat_sector[FAT_SECTOR_SIZE];
    uint8_t scratch[FAT_SECTOR_SIZE];
} Fat;

typedef struct FatEntry {
    char name[FAT_NAME_MAX];
    uint32_t size;
    uint32_t first_cluster;
    uint32_t modified;
    bool is_directory;
    bool contiguous;
} FatEntry;

typedef struct FatDir {
    uint32_t cluster;
    uint32_t sector;
    uint32_t entry;
    uint32_t clusters_left;
    bool contiguous;
    bool finished;
} FatDir;

bool fat_mount(Fat *fat, BlockDevice device);
FatDir fat_root(const Fat *fat);
bool fat_open_dir(const Fat *fat, const FatEntry *directory, FatDir *dir);
bool fat_next(Fat *fat, FatDir *dir, FatEntry *entry);
bool fat_find(Fat *fat, const char *path, FatEntry *entry);
void fat_detect_contiguous(Fat *fat, FatEntry *file);
bool fat_file_sector(Fat *fat, const FatEntry *file, uint32_t index, uint32_t *sector);
uint32_t fat_read(Fat *fat, const FatEntry *file, uint32_t offset, void *buffer, uint32_t length);
