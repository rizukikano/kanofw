#include "library_file.h"

#include <stddef.h>
#include <string.h>

enum {
    MAGIC = 0x4C57464E,
    VERSION = 4,
    NO_SECTOR = 0xFFFFFFFFu,
    MAX_TITLE_BYTES = 1 << 18,
    LAYOUT = sizeof(IndexTrack) | sizeof(IndexAlbum) << 8 | sizeof(IndexName) << 16 |
             sizeof(IndexPlaylist) << 24,
    HASH_SEED = 2166136261u,
    HASH_PRIME = 16777619u
};

typedef struct Header {
    uint32_t magic;
    uint32_t version;
    uint32_t layout;
    uint32_t signature;
    uint32_t tracks;
    uint32_t albums;
    uint32_t artists;
    uint32_t genres;
    uint32_t playlists;
    uint32_t pool_used;
    uint32_t titles_base;
    uint32_t titles_used;
    uint32_t files_seen;
    uint32_t truncated;
    uint32_t hash;
} Header;

typedef struct Stream {
    const LibraryDevice *device;
    uint32_t sector;
    uint32_t fill;
    uint32_t hash;
    bool writing;
    bool ok;
} Stream;

static uint8_t block[LIBRARY_SECTOR_BYTES];
static uint32_t block_holds;

static void move_block(Stream *stream)
{
    const LibraryDevice *device = stream->device;
    block_holds = NO_SECTOR;
    stream->ok = stream->sector < device->sectors &&
                 (stream->writing ? device->write(device->context, stream->sector, block)
                                  : device->read(device->context, stream->sector, block));
    stream->sector++;
    stream->fill = 0;
}

static void transfer(Stream *stream, void *data, uint32_t length)
{
    uint8_t *bytes = data;
    while (length > 0 && stream->ok) {
        if (!stream->writing && stream->fill == LIBRARY_SECTOR_BYTES) {
            move_block(stream);
            continue;
        }
        uint32_t room = LIBRARY_SECTOR_BYTES - stream->fill;
        uint32_t take = length < room ? length : room;
        if (stream->writing) {
            memcpy(block + stream->fill, bytes, take);
        } else if (bytes != NULL) {
            memcpy(bytes, block + stream->fill, take);
        }
        for (uint32_t index = 0; index < take; index++) {
            stream->hash = (stream->hash ^ block[stream->fill + index]) * HASH_PRIME;
        }
        stream->fill += take;
        bytes = bytes != NULL ? bytes + take : NULL;
        length -= take;
        if (stream->writing && stream->fill == LIBRARY_SECTOR_BYTES) {
            move_block(stream);
        }
    }
}

static uint32_t sealed(uint32_t hash, const Header *header)
{
    const uint8_t *bytes = (const uint8_t *)header;
    for (uint32_t index = 0; index < offsetof(Header, hash); index++) {
        hash = (hash ^ bytes[index]) * HASH_PRIME;
    }
    return hash;
}

static void transfer_index(Stream *stream, LibraryIndex *index)
{
    transfer(stream, index->tracks, (uint32_t)index->track_count * sizeof index->tracks[0]);
    transfer(stream, index->albums, (uint32_t)index->album_count * sizeof index->albums[0]);
    transfer(stream, index->artists, (uint32_t)index->artist_count * sizeof index->artists[0]);
    transfer(stream, index->genres, (uint32_t)index->genre_count * sizeof index->genres[0]);
    transfer(stream, index->playlists,
             (uint32_t)index->playlist_count * sizeof index->playlists[0]);
    transfer(stream, index->pool, index->pool_used);
    char *titles = stream->writing ? index->titles + (index->titles_size - index->titles_used) : NULL;
    transfer(stream, titles, index->titles_used);
}

static uint32_t titles_position(const LibraryIndex *index)
{
    return LIBRARY_SECTOR_BYTES + (uint32_t)index->track_count * sizeof index->tracks[0] +
           (uint32_t)index->album_count * sizeof index->albums[0] +
           (uint32_t)index->artist_count * sizeof index->artists[0] +
           (uint32_t)index->genre_count * sizeof index->genres[0] +
           (uint32_t)index->playlist_count * sizeof index->playlists[0] + index->pool_used;
}

bool library_file_title(const LibraryIndex *index, const LibraryDevice *device, uint32_t title,
                        char *out, uint32_t capacity)
{
    uint32_t base = index->titles_size - index->titles_used;
    uint32_t length = 0;
    out[0] = '\0';
    if (title < base || title >= index->titles_size) {
        return false;
    }
    uint32_t position = titles_position(index) + (title - base);
    uint32_t end = position + (index->titles_size - title);
    for (; position < end && length + 1 < capacity; position++) {
        uint32_t sector = position / LIBRARY_SECTOR_BYTES;
        if (sector != block_holds) {
            block_holds = NO_SECTOR;
            if (sector >= device->sectors || !device->read(device->context, sector, block)) {
                out[0] = '\0';
                return false;
            }
            block_holds = sector;
        }
        char value = (char)block[position % LIBRARY_SECTOR_BYTES];
        if (value == '\0') {
            break;
        }
        out[length++] = value;
    }
    out[length] = '\0';
    return true;
}

bool library_file_load(LibraryIndex *index, uint32_t signature, const LibraryDevice *device)
{
    Header header;
    block_holds = NO_SECTOR;
    if (device->sectors == 0 || !device->read(device->context, 0, block)) {
        return false;
    }
    memcpy(&header, block, sizeof header);
    if (header.magic != MAGIC || header.version != VERSION || header.layout != LAYOUT ||
        header.signature != signature || header.tracks > INDEX_MAX_TRACKS ||
        header.albums > INDEX_MAX_ALBUMS || header.artists > INDEX_MAX_ARTISTS ||
        header.genres > INDEX_MAX_GENRES || header.playlists > INDEX_MAX_PLAYLISTS || header.pool_used > index->pool_size ||
        header.titles_base > MAX_TITLE_BYTES || header.titles_used > MAX_TITLE_BYTES) {
        return false;
    }
    index->track_count = (int)header.tracks;
    index->album_count = (int)header.albums;
    index->artist_count = (int)header.artists;
    index->genre_count = (int)header.genres;
    index->playlist_count = (int)header.playlists;
    index->pool_used = header.pool_used;
    index->titles_size = header.titles_base + header.titles_used;
    index->titles_used = header.titles_used;
    index->files_seen = header.files_seen;
    index->truncated = header.truncated != 0;
    index->signature = signature;
    Stream stream = {device, 1, LIBRARY_SECTOR_BYTES, HASH_SEED, false, true};
    transfer_index(&stream, index);
    return stream.ok && sealed(stream.hash, &header) == header.hash;
}

bool library_file_store(LibraryIndex *index, uint32_t signature, const LibraryDevice *device)
{
    Stream stream = {device, 1, 0, HASH_SEED, true, true};
    transfer_index(&stream, index);
    if (stream.ok && stream.fill > 0) {
        memset(block + stream.fill, 0, LIBRARY_SECTOR_BYTES - stream.fill);
        move_block(&stream);
    }
    if (!stream.ok) {
        return false;
    }
    Header header = {MAGIC, VERSION, LAYOUT, signature, (uint32_t)index->track_count,
                     (uint32_t)index->album_count, (uint32_t)index->artist_count,
                     (uint32_t)index->genre_count, (uint32_t)index->playlist_count, index->pool_used,
                     index->titles_size - index->titles_used, index->titles_used, index->files_seen,
                     index->truncated ? 1u : 0u, 0};
    header.hash = sealed(stream.hash, &header);
    block_holds = NO_SECTOR;
    memset(block, 0, sizeof block);
    memcpy(block, &header, sizeof header);
    return device->write(device->context, 0, block);
}
