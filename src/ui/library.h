#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct Album {
    const char *title;
    uint16_t artist;
    uint8_t genre;
    uint16_t year;
    uint16_t color;
    uint16_t first_track;
    uint16_t track_count;
} Album;

typedef struct Track {
    uint16_t album;
    uint8_t number;
    uint16_t seconds;
    uint8_t format;
    uint16_t kbps;
} Track;

typedef struct Cover {
    const uint16_t *pixels;
    int side;
} Cover;

bool library_cover(int album, Cover *cover);
int library_album_count(void);
Album library_album(int index);
int library_track_count(void);
int library_playlist_count(void);
const char *library_playlist_name(int playlist);
int library_playlist_size(int playlist);
int library_playlist_track(int playlist, int position);
uint32_t library_name_memory_free(void);
Track library_track(int index);
const char *library_track_title(int index);
uint32_t library_track_id(int index);
int library_artist_count(void);
const char *library_artist(int index);
int library_artist_album_count(int artist);
int library_genre_count(void);
const char *library_genre(int index);
uint16_t library_genre_color(int index);
