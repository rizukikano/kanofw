#include "library_view.h"

#include <stddef.h>

#include "covers.h"

#include "gfx.h"
#include "library.h"

enum {
    PALETTE_SIZE = 6,
    DARKEN_ALPHA = 70
};

static const uint16_t GENRE_COLORS[PALETTE_SIZE] = {
    RGB565(0xF0, 0x62, 0x92), RGB565(0xE5, 0x39, 0x35), RGB565(0xFF, 0xB3, 0x00),
    RGB565(0x29, 0xB6, 0xF6), RGB565(0x9C, 0xCC, 0x65), RGB565(0xB3, 0x9D, 0xDB),
};

#ifdef __arm__
#define NAME_POOL_SECTION __attribute__((section(".high_ram")))
#else
#define NAME_POOL_SECTION
#endif

#define NAME_POOL_BYTES 0x20000u

static LibraryIndex data;
static Fat *card;
static char name_pool[NAME_POOL_BYTES] NAME_POOL_SECTION;

static uint32_t hash_text(const char *a, const char *b)
{
    uint32_t hash = 2166136261u;
    for (const char *text = a; *text != '\0'; text++) {
        hash = (hash ^ (uint8_t)*text) * 16777619u;
    }
    for (const char *text = b; *text != '\0'; text++) {
        hash = (hash ^ (uint8_t)*text) * 16777619u;
    }
    return hash;
}

static uint16_t cover_top(uint32_t hash)
{
    uint32_t channel[3];
    for (uint32_t index = 0; index < 3; index++) {
        channel[index] = 60 + (hash >> (8 + index * 5) & 63) * 2;
    }
    channel[hash % 3] = 190 + (hash >> 24 & 63);
    return RGB565(channel[0], channel[1], channel[2]);
}

static bool name_pool_works(void)
{
    static const uint8_t PATTERNS[2] = {0xA5, 0x5A};
    for (int pass = 0; pass < 2; pass++) {
        for (uint32_t offset = 0; offset < NAME_POOL_BYTES; offset += 997) {
            name_pool[offset] = (char)(PATTERNS[pass] ^ (uint8_t)offset);
        }
        for (uint32_t offset = 0; offset < NAME_POOL_BYTES; offset += 997) {
            if ((uint8_t)name_pool[offset] != (uint8_t)(PATTERNS[pass] ^ (uint8_t)offset)) {
                return false;
            }
        }
    }
    return true;
}

LibraryLoad library_view_load(Fat *fat, const LibraryDevice *saved, IndexProgress progress,
                              void *context)
{
    card = fat;
    covers_reset();
    data.pool = name_pool;
    data.pool_size = NAME_POOL_BYTES;
    if (data.tracks == NULL || !name_pool_works()) {
        return (LibraryLoad){false, false, 0, LIBRARY_NO_FILE};
    }
    if (saved != NULL && library_file_load(&data, index_signature(fat), saved)) {
        return (LibraryLoad){true, data.truncated, data.track_count, LIBRARY_LOADED};
    }
    index_build(&data, fat, progress, context);
    for (int position = 0; position < data.album_count; position++) {
        IndexAlbum *album = &data.albums[position];
        album->original = cover_top(hash_text(index_text(&data, album->title),
                                              index_text(&data, data.artists[album->artist].text)));
    }
    LibrarySaved state = LIBRARY_NO_FILE;
    if (saved != NULL) {
        state = library_file_store(&data, data.signature, saved) ? LIBRARY_STORED
                                                                 : LIBRARY_STORE_FAILED;
    }
    return (LibraryLoad){true, data.truncated, data.track_count, state};
}

uint8_t *library_view_spare(uint32_t *bytes)
{
    uint32_t used = (data.pool_used + 3u) & ~3u;
    *bytes = used < NAME_POOL_BYTES ? NAME_POOL_BYTES - used : 0;
    return (uint8_t *)name_pool + used;
}

uint32_t library_name_memory_free(void)
{
    uint32_t bytes;
    library_view_spare(&bytes);
    return bytes;
}

uint32_t library_view_memory_needed(void)
{
    return INDEX_MAX_TRACKS * sizeof(IndexTrack);
}

void library_view_set_memory(void *memory, uint32_t bytes)
{
    data.tracks = bytes >= library_view_memory_needed() ? memory : NULL;
}

const LibraryIndex *library_view_index(void)
{
    return card != NULL ? &data : NULL;
}

Fat *library_view_fat(void)
{
    return card;
}

int library_album_count(void)
{
    return data.album_count;
}

Album library_album(int index)
{
    const IndexAlbum *source = &data.albums[index];
    uint16_t top = source->original;
    return (Album){index_text(&data, source->title),
                   source->artist,
                   source->genre,
                   source->year,
                   top,
                   gfx_blend(top, RGB565(0, 0, 0), DARKEN_ALPHA),
                   source->first_track,
                   source->track_count};
}

int library_track_count(void)
{
    return data.track_count;
}

uint32_t library_track_id(int index)
{
    return data.tracks[index].first_cluster;
}

Track library_track(int index)
{
    const IndexTrack *source = &data.tracks[index];
    return (Track){index_text(&data, source->title), source->album, source->number,
                   source->seconds};
}

int library_artist_count(void)
{
    return data.artist_count;
}

const char *library_artist(int index)
{
    return index_text(&data, data.artists[index].text);
}

int library_genre_count(void)
{
    return data.genre_count;
}

const char *library_genre(int index)
{
    return index_text(&data, data.genres[index].text);
}

uint16_t library_genre_color(int index)
{
    return GENRE_COLORS[index % PALETTE_SIZE];
}
