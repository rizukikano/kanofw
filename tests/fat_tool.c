#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../src/fs/fat.h"

static bool read_sectors(void *context, uint32_t sector, uint32_t count, void *buffer)
{
    FILE *image = context;
    if (fseek(image, (long)sector * FAT_SECTOR_SIZE, SEEK_SET) != 0) {
        return false;
    }
    return fread(buffer, FAT_SECTOR_SIZE, count, image) == count;
}

static int list_directory(Fat *fat, const char *path)
{
    FatEntry directory;
    FatDir dir;
    if (!fat_find(fat, path, &directory) || !fat_open_dir(fat, &directory, &dir)) {
        return 2;
    }
    FatEntry entry;
    while (fat_next(fat, &dir, &entry)) {
        printf("%c\t%u\t%s\n", entry.is_directory ? 'D' : 'F', (unsigned)entry.size, entry.name);
    }
    return 0;
}

static int cat_file_entry(Fat *fat, const FatEntry *file, uint32_t offset, uint32_t length)
{
    uint8_t *buffer = malloc(length > 0 ? length : 1);
    uint32_t got = fat_read(fat, file, offset, buffer, length);
    fwrite(buffer, 1, got, stdout);
    free(buffer);
    return 0;
}

static int cat_file(Fat *fat, const char *path, uint32_t offset, uint32_t length)
{
    FatEntry file;
    if (!fat_find(fat, path, &file)) {
        return 2;
    }
    uint8_t *buffer = malloc(length > 0 ? length : 1);
    uint32_t got = fat_read(fat, &file, offset, buffer, length);
    fwrite(buffer, 1, got, stdout);
    free(buffer);
    return 0;
}

static void decode_hex_path(char *path)
{
    if (strncmp(path, "hex:", 4) != 0) {
        return;
    }
    size_t out = 0;
    for (const char *in = path + 4; in[0] != '\0' && in[1] != '\0'; in += 2) {
        char pair[3] = {in[0], in[1], '\0'};
        path[out++] = (char)strtoul(pair, NULL, 16);
    }
    path[out] = '\0';
}

int main(int argc, char **argv)
{
    if (argc >= 4) {
        decode_hex_path(argv[3]);
    }
    if (argc < 4) {
        return 64;
    }
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    FILE *image = fopen(argv[1], "rb");
    static Fat fat;
    if (image == NULL || !fat_mount(&fat, (BlockDevice){read_sectors, image})) {
        return 3;
    }
    if (argv[2][0] == 'p') {
        FatEntry file;
        if (!fat_find(&fat, argv[3], &file)) {
            return 2;
        }
        fat_detect_contiguous(&fat, &file);
        printf("%d\n", file.contiguous);
        return cat_file_entry(&fat, &file, 0, file.size);
    }
    if (argv[2][0] == 's') {
        FatEntry file;
        if (!fat_find(&fat, argv[3], &file)) {
            return 2;
        }
        fat_detect_contiguous(&fat, &file);
        uint32_t sector = 0;
        uint32_t index = 0;
        for (; fat_file_sector(&fat, &file, index, &sector); index++) {
            printf("%u\n", sector);
        }
        return fat_file_sector(&fat, &file, index + 1000, &sector) ? 9 : 0;
    }
    if (argv[2][0] == 'l') {
        return list_directory(&fat, argv[3]);
    }
    if (argc != 6) {
        return 64;
    }
    return cat_file(&fat, argv[3], (uint32_t)strtoul(argv[4], NULL, 10),
                    (uint32_t)strtoul(argv[5], NULL, 10));
}
