#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/library/index.h"
#include "../src/library/library_file.h"

#ifndef POOL_BYTES
#define POOL_BYTES 65536
#endif

static LibraryIndex index_data;
static char pool[POOL_BYTES];
static IndexTrack track_storage[INDEX_MAX_TRACKS];
static Fat fat;

static bool read_sectors(void *context, uint32_t sector, uint32_t count, void *buffer)
{
    FILE *image = context;
    return fseek(image, (long)sector * FAT_SECTOR_SIZE, SEEK_SET) == 0 &&
           fread(buffer, FAT_SECTOR_SIZE, count, image) == count;
}

static void count_progress(void *context, int tracks)
{
    *(int *)context = tracks;
}

static FatEntry library_entry;
static FILE *library_image;
static char title_buffer[1 << 18];
static LibraryDevice title_device;
static bool titles_on_card;

static bool library_seek(uint32_t index)
{
    uint32_t sector;
    return fat_file_sector(&fat, &library_entry, index, &sector) && sector >= fat.data_start &&
           fseek(library_image, (long)sector * FAT_SECTOR_SIZE, SEEK_SET) == 0;
}

static bool read_library(void *context, uint32_t index, void *buffer)
{
    (void)context;
    return library_seek(index) && fread(buffer, FAT_SECTOR_SIZE, 1, library_image) == 1;
}

static bool write_library(void *context, uint32_t index, const void *buffer)
{
    (void)context;
    return library_seek(index) && fwrite(buffer, FAT_SECTOR_SIZE, 1, library_image) == 1 &&
           fflush(library_image) == 0;
}

static void build_or_load(FILE *image, bool use_file, int *progress)
{
    LibraryDevice device = {read_library, write_library, NULL, 0};
    library_image = image;
    bool found = use_file && fat_find(&fat, "/kanofw.lib", &library_entry);
    if (found) {
        fat_detect_contiguous(&fat, &library_entry);
        device.sectors = library_entry.size / LIBRARY_SECTOR_BYTES;
    }
    index_data.titles = found ? title_buffer : pool;
    index_data.titles_size = found ? sizeof title_buffer : POOL_BYTES;
    bool loaded = found && library_file_load(&index_data, index_signature(&fat), &device);
    bool stored = false;
    if (!loaded) {
        index_build(&index_data, &fat, count_progress, progress);
        stored = found && library_file_store(&index_data, index_data.signature, &device);
    }
    title_device = device;
    titles_on_card = loaded || stored;
    if (titles_on_card) {
        memset(title_buffer, '?', sizeof title_buffer);
    }
    if (use_file) {
        printf("saved|%d|%d|%d\n", found, loaded, stored);
    }
}

static const char *title_of(const IndexTrack *track)
{
    static char text[128];
    if (!titles_on_card) {
        return index_title(&index_data, track->title);
    }
    return library_file_title(&index_data, &title_device, track->title, text, sizeof text)
               ? text
               : "<unreadable>";
}

int main(int argc, char **argv)
{
    bool use_file = argc == 3 && strcmp(argv[2], "save") == 0;
    FILE *image = argc == 2 ? fopen(argv[1], "rb") : use_file ? fopen(argv[1], "r+b") : NULL;
    if (image == NULL || !fat_mount(&fat, (BlockDevice){read_sectors, image})) {
        return 3;
    }
    int progress = 0;
    index_data.tracks = track_storage;
    index_data.pool = pool;
    index_data.pool_size = POOL_BYTES;
    build_or_load(image, use_file, &progress);
    printf("summary|%d|%d|%d|%d|%u|%d|%d\n", index_data.track_count, index_data.album_count,
           index_data.artist_count, index_data.genre_count, (unsigned)index_data.files_seen,
           index_data.truncated, progress);
    printf("signature|%u|%u\n", (unsigned)index_data.signature, (unsigned)index_signature(&fat));
    for (int i = 0; i < index_data.playlist_count; i++) {
        printf("playlist|%s", index_text(&index_data, index_data.playlists[i].name));
        for (int position = 0; position < (int)index_data.playlists[i].count; position++) {
            int track = index_playlist_track(&index_data, i, position);
            printf("|%s", track >= 0 ? title_of(&index_data.tracks[track]) : "?");
        }
        printf("\n");
    }
    for (int i = 0; i < index_data.artist_count; i++) {
        printf("artist|%s\n", index_text(&index_data, index_data.artists[i].text));
    }
    for (int i = 0; i < index_data.genre_count; i++) {
        printf("genre|%s\n", index_text(&index_data, index_data.genres[i].text));
    }
    for (int i = 0; i < index_data.album_count; i++) {
        const IndexAlbum *album = &index_data.albums[i];
        const char *genre = album->genre == INDEX_NO_GENRE
                                ? "-"
                                : index_text(&index_data, index_data.genres[album->genre].text);
        printf("album|%s|%s|%u|%s|%u|%u\n", index_text(&index_data, album->title),
               index_text(&index_data, index_data.artists[album->artist].text), album->year, genre,
               album->first_track, album->track_count);
        printf("cover|%s|%u\n", index_text(&index_data, album->title), album->cover_size);
    }
    for (int i = 0; i < index_data.track_count; i++) {
        const IndexTrack *track = &index_data.tracks[i];
        printf("track|%s|%u|%u|%s|%u|%u|%u|%u\n",
               index_text(&index_data, index_data.albums[track->album].title), track->disc,
               track->number, title_of(track), track->seconds, (unsigned)index_track_format(track),
               (unsigned)track->size, (unsigned)track->first_cluster);
    }
    return 0;
}
