#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    TAG_TITLE_MAX = 128,
    TAG_NAME_MAX = 96,
    TAG_GENRE_MAX = 32
};

typedef struct ByteSource {
    bool (*read)(void *context, uint32_t offset, void *buffer, uint32_t length);
    void *context;
    uint32_t size;
} ByteSource;

typedef enum MediaFormat {
    MEDIA_UNKNOWN,
    MEDIA_FLAC,
    MEDIA_MP3,
    MEDIA_WAV,
    MEDIA_M4A
} MediaFormat;

enum {
    TAG_GAIN_TRACK = 1,
    TAG_GAIN_ALBUM = 2
};

typedef struct TrackTags {
    MediaFormat format;
    char title[TAG_TITLE_MAX];
    char artist[TAG_NAME_MAX];
    char album[TAG_NAME_MAX];
    char album_artist[TAG_NAME_MAX];
    char genre[TAG_GENRE_MAX];
    uint16_t year;
    uint8_t track;
    uint8_t disc;
    uint32_t duration_ms;
    uint32_t sample_rate;
    uint8_t channels;
    uint8_t bits;
    int16_t gain_track_cb;
    int16_t gain_album_cb;
    uint8_t gain_flags;
    uint32_t picture_offset;
    uint32_t picture_size;
    bool picture_is_front;
} TrackTags;

bool tags_read(const ByteSource *source, TrackTags *tags);
