#include <stdio.h>
#include <stdlib.h>

#include "../src/library/index.h"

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

int main(int argc, char **argv)
{
    FILE *image = argc == 2 ? fopen(argv[1], "rb") : NULL;
    if (image == NULL || !fat_mount(&fat, (BlockDevice){read_sectors, image})) {
        return 3;
    }
    int progress = 0;
    index_data.tracks = track_storage;
    index_data.pool = pool;
    index_data.pool_size = POOL_BYTES;
    index_build(&index_data, &fat, count_progress, &progress);
    printf("summary|%d|%d|%d|%d|%u|%d|%d\n", index_data.track_count, index_data.album_count,
           index_data.artist_count, index_data.genre_count, (unsigned)index_data.files_seen,
           index_data.truncated, progress);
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
               track->number, index_text(&index_data, track->title), track->seconds, track->format,
               (unsigned)track->size, (unsigned)track->first_cluster);
    }
    return 0;
}
