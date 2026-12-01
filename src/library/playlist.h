#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    PLAYLIST_LINE_BYTES = 256
};

typedef struct PlaylistReader {
    char line[PLAYLIST_LINE_BYTES];
    uint16_t length;
    uint8_t mark_left;
    bool overflow;
} PlaylistReader;

void playlist_reader_init(PlaylistReader *reader);
bool playlist_reader_feed(PlaylistReader *reader, uint8_t byte);
bool playlist_reader_finish(PlaylistReader *reader);
const char *playlist_base_name(const char *line);
bool playlist_resolve(const char *folder, const char *line, char *out, uint32_t capacity);
