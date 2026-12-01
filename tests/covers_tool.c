#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/library/covers.h"
#include "../src/library/library_view.h"
#include "../src/ui/library.h"

static Fat fat;

static bool read_sectors(void *context, uint32_t sector, uint32_t count, void *buffer)
{
    FILE *image = context;
    return fseek(image, (long)sector * FAT_SECTOR_SIZE, SEEK_SET) == 0 &&
           fread(buffer, FAT_SECTOR_SIZE, count, image) == count;
}

static bool always(void *context)
{
    (void)context;
    return true;
}

static bool never(void *context)
{
    (void)context;
    return false;
}

static void want(const char *argument)
{
    int album = atoi(argument);
    bool large = strchr(argument, 'L') != NULL;
    Cover cover;
    if (!library_cover(album, large, &cover)) {
        printf("want %d %c: none\n", album, large ? 'L' : 'S');
        return;
    }
    uint16_t center = cover.pixels[(cover.side / 2) * cover.side + cover.side / 2];
    printf("want %d %c: side %d rgb %d %d %d\n", album, large ? 'L' : 'S', cover.side,
           (center >> 11) * 255 / 31, (center >> 5 & 63) * 255 / 63, (center & 31) * 255 / 31);
}

int main(int argc, char **argv)
{
    Cover before;
    printf("before load: %d\n", library_cover(0, false, &before));
    FILE *image = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (image == NULL || !fat_mount(&fat, (BlockDevice){read_sectors, image})) {
        return 3;
    }
    static _Alignas(8) uint8_t memory[(160 * 160 + 8 * 104 * 104) * 2 + 40000];
    covers_set_memory(memory, covers_memory_needed());
    static IndexTrack track_storage[INDEX_MAX_TRACKS];
    library_view_set_memory(track_storage, sizeof track_storage);
    LibraryLoad load = library_view_load(&fat, NULL, NULL, NULL);
    printf("loaded %d tracks, %d albums\n", load.tracks, library_album_count());
    for (int index = 2; index < argc; index++) {
        if (strncmp(argv[index], "want:", 5) == 0) {
            want(argv[index] + 5);
        } else if (strcmp(argv[index], "service") == 0) {
            printf("service: %d\n", covers_service(always, NULL));
        } else if (strcmp(argv[index], "abort") == 0) {
            printf("abort: %d\n", covers_service(never, NULL));
        } else if (strcmp(argv[index], "frame") == 0) {
            covers_frame_done();
        } else if (strcmp(argv[index], "wanted") == 0) {
            printf("wanted: %d\n", covers_wanted());
        }
    }
    return 0;
}
