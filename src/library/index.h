#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "fat.h"
#include "tags.h"

#ifndef INDEX_MAX_TRACKS
#define INDEX_MAX_TRACKS 5000
#endif

enum {
    INDEX_MAX_ALBUMS = 1024,
    INDEX_MAX_ARTISTS = 512,
    INDEX_MAX_GENRES = 64,
    INDEX_NO_GENRE = 0xFF,
    INDEX_MAX_DEPTH = 8,
    INDEX_MAX_PLAYLISTS = 16,
    INDEX_PLAYLIST_SONGS = 512
};

typedef struct IndexTrack {
    uint32_t first_cluster;
    uint32_t size;
    uint16_t album;
    uint16_t seconds;
    uint32_t title : 18;
    uint32_t number : 8;
    uint32_t disc : 3;
    uint32_t format : 2;
    uint32_t contiguous : 1;
} IndexTrack;

static inline MediaFormat index_track_format(const IndexTrack *track)
{
    return (MediaFormat)(track->format + 1);
}

typedef struct IndexAlbum {
    uint32_t title;
    uint16_t artist;
    uint16_t first_track;
    uint16_t track_count;
    uint16_t year;
    uint16_t original;
    uint8_t genre;
    uint32_t cover_cluster;
    uint32_t cover_size;
} IndexAlbum;

typedef struct IndexName {
    uint32_t text;
    uint16_t original;
} IndexName;

typedef struct IndexPlaylist {
    uint32_t name;
    uint32_t entries;
    uint32_t count;
} IndexPlaylist;

typedef struct LibraryIndex {
    IndexTrack *tracks;
    IndexAlbum albums[INDEX_MAX_ALBUMS];
    IndexName artists[INDEX_MAX_ARTISTS];
    IndexName genres[INDEX_MAX_GENRES];
    int track_count;
    int album_count;
    int artist_count;
    int genre_count;
    IndexPlaylist playlists[INDEX_MAX_PLAYLISTS];
    int playlist_count;
    uint32_t pool_used;
    uint32_t files_seen;
    uint32_t signature;
    bool truncated;
    char *pool;
    uint32_t pool_size;
    char *titles;
    uint32_t titles_size;
    uint32_t titles_used;
} LibraryIndex;

typedef void (*IndexProgress)(void *context, int tracks);

void index_build(LibraryIndex *index, Fat *fat, IndexProgress progress, void *context);
uint32_t index_signature(Fat *fat);
int index_playlist_track(const LibraryIndex *index, int playlist, int position);
const char *index_text(const LibraryIndex *index, uint32_t offset);
const char *index_title(const LibraryIndex *index, uint32_t offset);
