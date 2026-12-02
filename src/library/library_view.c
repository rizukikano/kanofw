#include "library_view.h"

#include <stddef.h>
#include <string.h>

#include "covers.h"

#include "gfx.h"
#include "library.h"

enum {
    PALETTE_SIZE = 6,
    TITLE_CACHE = 12,
    TITLE_BYTES = 128,
    MAX_TITLE_BUFFER = 1 << 18
};

typedef struct CachedTitle {
    uint32_t owner;
    uint32_t used_at;
    char text[TITLE_BYTES];
} CachedTitle;

static const uint16_t GENRE_COLORS[PALETTE_SIZE] = {
    RGB565(0xF0, 0x62, 0x92), RGB565(0xE5, 0x39, 0x35), RGB565(0xFF, 0xB3, 0x00),
    RGB565(0x29, 0xB6, 0xF6), RGB565(0x9C, 0xCC, 0x65), RGB565(0xB3, 0x9D, 0xDB),
};

#ifdef __arm__
#define NAME_POOL_SECTION __attribute__((section(".high_ram")))
#else
#define NAME_POOL_SECTION
#endif

#define NAME_POOL_BYTES 0x10000u

static LibraryIndex data;
static Fat *card;
static char name_pool[NAME_POOL_BYTES] NAME_POOL_SECTION;
static CachedTitle title_cache[TITLE_CACHE];
static uint16_t artist_albums[INDEX_MAX_ARTISTS];
static uint32_t title_clock;
static LibraryDevice title_device;
static bool titles_on_card;
static bool force_scan;
static char *scratch;
static uint32_t scratch_bytes;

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

static void scan(Fat *fat, char *titles, uint32_t titles_size, IndexProgress progress,
                 void *context)
{
    data.titles = titles;
    data.titles_size = titles_size;
    index_build(&data, fat, progress, context);
    for (int position = 0; position < data.album_count; position++) {
        IndexAlbum *album = &data.albums[position];
        album->original = cover_top(hash_text(index_text(&data, album->title),
                                              index_text(&data, data.artists[album->artist].text)));
    }
}

void library_view_force_rescan(void)
{
    force_scan = true;
}

static LibraryLoad load(Fat *fat, const LibraryDevice *saved, IndexProgress progress,
                        void *context)
{
    card = fat;
    bool reuse_saved = !force_scan;
    force_scan = false;
    covers_reset();
    titles_on_card = false;
    for (int entry = 0; entry < TITLE_CACHE; entry++) {
        title_cache[entry].owner = 0;
    }
    data.pool = name_pool;
    data.pool_size = NAME_POOL_BYTES;
    if (data.tracks == NULL || !name_pool_works()) {
        return (LibraryLoad){false, false, 0, LIBRARY_NO_FILE};
    }
    LibrarySaved state = saved != NULL ? LIBRARY_STORE_FAILED : LIBRARY_NO_FILE;
    if (saved != NULL && scratch != NULL &&
        saved->sectors >= LIBRARY_FILE_BYTES / LIBRARY_SECTOR_BYTES) {
        title_device = *saved;
        data.titles = NULL;
        titles_on_card = reuse_saved && library_file_load(&data, index_signature(fat), saved);
        if (titles_on_card) {
            return (LibraryLoad){true, data.truncated, data.track_count, LIBRARY_LOADED};
        }
        scan(fat, scratch, scratch_bytes, progress, context);
        titles_on_card = library_file_store(&data, data.signature, saved);
        if (titles_on_card) {
            data.titles = NULL;
            return (LibraryLoad){true, data.truncated, data.track_count, LIBRARY_STORED};
        }
    }
    scan(fat, name_pool, NAME_POOL_BYTES, progress, context);
    return (LibraryLoad){true, data.truncated, data.track_count, state};
}

LibraryLoad library_view_load(Fat *fat, const LibraryDevice *saved, IndexProgress progress,
                              void *context)
{
    LibraryLoad result = load(fat, saved, progress, context);
    memset(artist_albums, 0, sizeof artist_albums);
    for (int album = 0; album < data.album_count; album++) {
        artist_albums[data.albums[album].artist]++;
    }
    return result;
}

int library_artist_album_count(int artist)
{
    return artist_albums[artist];
}

void library_view_set_scratch(void *memory, uint32_t bytes)
{
    scratch = memory;
    scratch_bytes = bytes < MAX_TITLE_BUFFER ? bytes : MAX_TITLE_BUFFER;
}

const char *library_track_title(int index)
{
    uint32_t title = data.tracks[index].title;
    if (!titles_on_card) {
        return index_title(&data, title);
    }
    CachedTitle *oldest = &title_cache[0];
    title_clock++;
    for (int entry = 0; entry < TITLE_CACHE; entry++) {
        CachedTitle *cached = &title_cache[entry];
        if (cached->owner == (uint32_t)index + 1) {
            cached->used_at = title_clock;
            return cached->text;
        }
        oldest = cached->used_at < oldest->used_at ? cached : oldest;
    }
    library_file_title(&data, &title_device, title, oldest->text, sizeof oldest->text);
    oldest->owner = (uint32_t)index + 1;
    oldest->used_at = title_clock;
    return oldest->text;
}

uint8_t *library_view_spare(uint32_t *bytes)
{
    uint32_t used = (data.pool_used + 3u) & ~3u;
    uint32_t taken = used + (data.titles == name_pool ? data.titles_used : 0);
    *bytes = taken < NAME_POOL_BYTES ? NAME_POOL_BYTES - taken : 0;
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
    return (Album){index_text(&data, source->title),
                   source->artist,
                   source->genre,
                   source->year,
                   source->original,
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
    uint32_t kbps = source->seconds != 0 ? source->size / 125u / source->seconds : 0;
    return (Track){source->album, source->number, source->seconds, (uint8_t)(source->format + 1),
                   (uint16_t)(kbps < 0xFFFF ? kbps : 0xFFFF)};
}

int library_playlist_count(void)
{
    return data.playlist_count;
}

const char *library_playlist_name(int playlist)
{
    return index_text(&data, data.playlists[playlist].name);
}

int library_playlist_size(int playlist)
{
    return (int)data.playlists[playlist].count;
}

int library_playlist_track(int playlist, int position)
{
    return index_playlist_track(&data, playlist, position);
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
