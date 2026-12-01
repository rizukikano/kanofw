#include "index.h"

#include <stddef.h>
#include <string.h>

#include "playlist.h"
#include "tags.h"

#define UNKNOWN_ARTIST "Unknown artist"
#define UNKNOWN_ALBUM "Unknown album"

enum {
    WINDOW_BYTES = 8192,
    PATH_BYTES = 400,
    PLAYLIST_MAX_BYTES = 262144,
    SIGNATURE_SEED = 2166136261u,
    SIGNATURE_PRIME = 16777619u
};

typedef struct FileSource {
    Fat *fat;
    const FatEntry *entry;
    uint32_t window_start;
    uint32_t window_length;
} FileSource;

static uint8_t window[WINDOW_BYTES];

typedef struct PendingPlaylist {
    uint32_t first_cluster;
    uint32_t size;
    uint32_t name;
    uint32_t folder;
    bool contiguous;
} PendingPlaylist;

typedef struct Scan {
    LibraryIndex *index;
    Fat *fat;
    IndexProgress progress;
    void *context;
    uint32_t signature;
    bool walk_only;
    TrackTags tags;
    char path[PATH_BYTES];
    uint32_t path_length;
    int path_overflow;
    PendingPlaylist pending[INDEX_MAX_PLAYLISTS];
    int pending_count;
} Scan;

static Scan scan_state;

typedef int (*Compare)(const void *a, const void *b, const LibraryIndex *index);

const char *index_text(const LibraryIndex *index, uint32_t offset)
{
    return index->pool + offset;
}

static char fold(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static const char *skip_article(const char *text)
{
    if (fold(text[0]) == 't' && fold(text[1]) == 'h' && fold(text[2]) == 'e' && text[3] == ' ' &&
        text[4] != '\0') {
        return text + 4;
    }
    return text;
}

static int compare_text(const char *a, const char *b)
{
    a = skip_article(a);
    b = skip_article(b);
    while (*a != '\0' && fold(*a) == fold(*b)) {
        a++;
        b++;
    }
    return (unsigned char)fold(*a) - (unsigned char)fold(*b);
}

static bool same_text(const char *a, const char *b)
{
    while (*a != '\0' && fold(*a) == fold(*b)) {
        a++;
        b++;
    }
    return *a == *b;
}

const char *index_title(const LibraryIndex *index, uint32_t offset)
{
    return index->titles + offset;
}

static uint32_t shared_bytes(const LibraryIndex *index, uint32_t other_use)
{
    return index->titles == index->pool ? other_use : 0;
}

static bool intern_title(LibraryIndex *index, const char *text, uint32_t *offset)
{
    size_t length = strlen(text) + 1;
    uint32_t taken = index->titles_used + shared_bytes(index, index->pool_used);
    if (index->titles_size > (1u << 18) || taken > index->titles_size ||
        length > index->titles_size - taken) {
        index->truncated = true;
        return false;
    }
    index->titles_used += (uint32_t)length;
    *offset = index->titles_size - index->titles_used;
    memcpy(index->titles + *offset, text, length);
    return true;
}

static bool intern(LibraryIndex *index, const char *text, uint32_t *offset)
{
    size_t length = strlen(text) + 1;
    uint32_t taken = index->pool_used + shared_bytes(index, index->titles_used);
    if (taken > index->pool_size || length > index->pool_size - taken ||
        index->pool_used >= (1u << 18)) {
        index->truncated = true;
        return false;
    }
    memcpy(index->pool + index->pool_used, text, length);
    *offset = index->pool_used;
    index->pool_used += (uint32_t)length;
    return true;
}

static int find_name(const LibraryIndex *index, const IndexName *names, int count, const char *text)
{
    for (int position = 0; position < count; position++) {
        if (same_text(index_text(index, names[position].text), text)) {
            return position;
        }
    }
    return -1;
}

static int add_name(LibraryIndex *index, IndexName *names, int *count, int capacity,
                    const char *text)
{
    int found = find_name(index, names, *count, text);
    if (found >= 0) {
        return found;
    }
    uint32_t offset;
    if (*count >= capacity || !intern(index, text, &offset)) {
        index->truncated = true;
        return -1;
    }
    names[*count] = (IndexName){offset, (uint16_t)*count};
    return (*count)++;
}

static int find_album(const LibraryIndex *index, const char *title, int artist)
{
    for (int position = 0; position < index->album_count; position++) {
        const IndexAlbum *album = &index->albums[position];
        if (album->artist == artist && same_text(index_text(index, album->title), title)) {
            return position;
        }
    }
    return -1;
}

static int add_album(LibraryIndex *index, const char *title, int artist, const TrackTags *tags,
                     int genre)
{
    int found = find_album(index, title, artist);
    if (found >= 0) {
        IndexAlbum *album = &index->albums[found];
        album->year = album->year != 0 ? album->year : tags->year;
        album->genre = album->genre != INDEX_NO_GENRE ? album->genre : (uint8_t)genre;
        return found;
    }
    uint32_t offset;
    if (index->album_count >= INDEX_MAX_ALBUMS || !intern(index, title, &offset)) {
        index->truncated = true;
        return -1;
    }
    index->albums[index->album_count] =
        (IndexAlbum){offset, (uint16_t)artist, 0, 0, tags->year, (uint16_t)index->album_count,
                     (uint8_t)genre, 0, 0};
    return index->album_count++;
}

static const char *extension_of(const char *name)
{
    const char *dot = NULL;
    for (; *name != '\0'; name++) {
        dot = *name == '.' ? name : dot;
    }
    return dot != NULL ? dot : name;
}

static bool is_audio_name(const char *name)
{
    const char *extension = extension_of(name);
    return same_text(extension, ".flac") || same_text(extension, ".mp3") ||
           same_text(extension, ".wav") || same_text(extension, ".m4a");
}

static void title_from_name(const char *name, char *out, size_t capacity, int *number)
{
    const char *end = extension_of(name);
    int value = 0;
    const char *cursor = name;
    while (cursor < end && *cursor >= '0' && *cursor <= '9' && value < 1000) {
        value = value * 10 + (*cursor++ - '0');
    }
    if (cursor != name && cursor < end && (*cursor == ' ' || *cursor == '-' || *cursor == '.' ||
                                           *cursor == '_')) {
        while (cursor < end && (*cursor == ' ' || *cursor == '-' || *cursor == '.' ||
                                *cursor == '_')) {
            cursor++;
        }
        *number = value;
        name = cursor;
    }
    size_t length = (size_t)(end - name);
    length = length < capacity - 1 ? length : capacity - 1;
    memcpy(out, name, length);
    out[length] = '\0';
}

static bool read_file(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    FileSource *file = context;
    if (length > WINDOW_BYTES / 2) {
        return fat_read(file->fat, file->entry, offset, buffer, length) == length;
    }
    if (offset < file->window_start || offset - file->window_start > file->window_length ||
        length > file->window_length - (offset - file->window_start)) {
        uint32_t start = offset - offset % FAT_SECTOR_SIZE;
        uint32_t wanted = file->entry->size - start;
        wanted = wanted < WINDOW_BYTES ? wanted : WINDOW_BYTES;
        file->window_start = start;
        file->window_length = fat_read(file->fat, file->entry, start, window, wanted);
        if (length > file->window_length || offset - start > file->window_length - length) {
            file->window_length = 0;
            return false;
        }
    }
    memcpy(buffer, window + (offset - file->window_start), length);
    return true;
}

static uint8_t clamp_byte(int value)
{
    return value < 0 ? 0 : value > 255 ? 255 : (uint8_t)value;
}

static void add_track(Scan *scan, const FatEntry *entry, const char *folder)
{
    LibraryIndex *index = scan->index;
    TrackTags *tags = &scan->tags;
    FileSource file = {scan->fat, entry, 0, 0};
    ByteSource source = {read_file, &file, entry->size};
    index->files_seen++;
    if (!tags_read(&source, tags)) {
        return;
    }
    if (index->track_count >= INDEX_MAX_TRACKS) {
        index->truncated = true;
        return;
    }
    char title[TAG_TITLE_MAX];
    int number = tags->track;
    title_from_name(entry->name, title, sizeof title, &number);
    const char *artist_name = tags->album_artist[0] != '\0' ? tags->album_artist
                              : tags->artist[0] != '\0'     ? tags->artist
                                                            : UNKNOWN_ARTIST;
    const char *album_name = tags->album[0] != '\0' ? tags->album
                             : folder[0] != '\0'    ? folder
                                                    : UNKNOWN_ALBUM;
    int artist = add_name(index, index->artists, &index->artist_count, INDEX_MAX_ARTISTS,
                          artist_name);
    int genre = tags->genre[0] != '\0' ? add_name(index, index->genres, &index->genre_count,
                                                  INDEX_MAX_GENRES, tags->genre)
                                       : -1;
    int album = artist >= 0 ? add_album(index, album_name, artist, tags,
                                        genre >= 0 ? genre : INDEX_NO_GENRE)
                            : -1;
    uint32_t title_offset;
    if (album < 0 ||
        !intern_title(index, tags->title[0] != '\0' ? tags->title : title, &title_offset)) {
        return;
    }
    uint32_t seconds = tags->duration_ms / 1000;
    index->tracks[index->track_count++] = (IndexTrack){
        .first_cluster = entry->first_cluster,
        .size = entry->size,
        .album = (uint16_t)album,
        .seconds = (uint16_t)(seconds > 0xFFFF ? 0xFFFF : seconds),
        .title = title_offset,
        .number = tags->track != 0 ? tags->track : clamp_byte(number),
        .disc = tags->disc > 7 ? 7 : tags->disc,
        .format = (uint32_t)tags->format - 1u,
        .contiguous = entry->contiguous,
    };
    if (scan->progress != NULL) {
        scan->progress(scan->context, index->track_count);
    }
}

static bool skipped_folder(const char *name)
{
    return name[0] == '.' || same_text(name, "System Volume Information") ||
           same_text(name, "$RECYCLE.BIN");
}

static int folder_image_rank(const char *name)
{
    static const char *const NAMES[] = {"cover.jpg", "folder.jpg", "front.jpg", "cover.jpeg",
                                        "folder.jpeg", "front.jpeg", "cover.png",
                                        "folder.png", "front.png"};
    for (int rank = 0; rank < (int)(sizeof NAMES / sizeof NAMES[0]); rank++) {
        if (same_text(name, NAMES[rank])) {
            return rank;
        }
    }
    return -1;
}

static void give_folder_image(LibraryIndex *index, int first_track, uint32_t cluster, uint32_t size)
{
    for (int track = first_track; track < index->track_count; track++) {
        IndexAlbum *album = &index->albums[index->tracks[track].album];
        if (album->cover_size == 0) {
            album->cover_cluster = cluster;
            album->cover_size = size;
        }
    }
}

static void mix_value(Scan *scan, uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8) {
        scan->signature = (scan->signature ^ (value >> shift & 0xFFu)) * SIGNATURE_PRIME;
    }
}

static void mix_entry(Scan *scan, const FatEntry *entry)
{
    for (const char *name = entry->name; *name != '\0'; name++) {
        scan->signature = (scan->signature ^ (uint8_t)*name) * SIGNATURE_PRIME;
    }
    mix_value(scan, entry->size);
    mix_value(scan, entry->first_cluster);
    mix_value(scan, entry->modified);
}

static bool is_playlist_name(const char *name)
{
    const char *extension = extension_of(name);
    return same_text(extension, ".m3u") || same_text(extension, ".m3u8");
}

static void note_playlist(Scan *scan, const FatEntry *entry)
{
    LibraryIndex *index = scan->index;
    char name[TAG_NAME_MAX];
    size_t length = (size_t)(extension_of(entry->name) - entry->name);
    length = length < sizeof name - 1 ? length : sizeof name - 1;
    while (length > 0 && ((unsigned char)entry->name[length] & 0xC0) == 0x80) {
        length--;
    }
    memcpy(name, entry->name, length);
    name[length] = '\0';
    PendingPlaylist *pending = &scan->pending[scan->pending_count];
    scan->path[scan->path_length] = '\0';
    if (scan->pending_count >= INDEX_MAX_PLAYLISTS || scan->path_overflow > 0 || entry->size == 0 ||
        length == 0 || !intern(index, name, &pending->name) ||
        !intern(index, scan->path, &pending->folder)) {
        return;
    }
    pending->first_cluster = entry->first_cluster;
    pending->size = entry->size;
    pending->contiguous = entry->contiguous;
    scan->pending_count++;
}

static bool enter_folder(Scan *scan, const char *name)
{
    size_t length = strlen(name);
    if (scan->path_overflow > 0 || length + 2 > PATH_BYTES - scan->path_length) {
        scan->path_overflow++;
        return false;
    }
    scan->path[scan->path_length++] = '/';
    memcpy(scan->path + scan->path_length, name, length);
    scan->path_length += (uint32_t)length;
    return true;
}

static void scan_folder(Scan *scan, const FatEntry *folder, int depth)
{
    FatDir dir;
    FatEntry entry;
    if (!fat_open_dir(scan->fat, folder, &dir)) {
        return;
    }
    int first_track = scan->walk_only ? 0 : scan->index->track_count;
    int image_rank = -1;
    uint32_t image_cluster = 0;
    uint32_t image_size = 0;
    while (fat_next(scan->fat, &dir, &entry)) {
        if (entry.is_directory) {
            if (depth < INDEX_MAX_DEPTH && !skipped_folder(entry.name)) {
                uint32_t length = scan->path_length;
                bool entered = enter_folder(scan, entry.name);
                scan_folder(scan, &entry, depth + 1);
                scan->path_length = length;
                scan->path_overflow -= entered ? 0 : 1;
            }
        } else if (is_audio_name(entry.name)) {
            mix_entry(scan, &entry);
            if (!scan->walk_only) {
                add_track(scan, &entry, folder->name);
            }
        } else if (is_playlist_name(entry.name)) {
            mix_entry(scan, &entry);
            if (!scan->walk_only) {
                note_playlist(scan, &entry);
            }
        } else {
            int rank = folder_image_rank(entry.name);
            if (rank >= 0) {
                mix_entry(scan, &entry);
            }
            if (rank >= 0 && entry.size > 0 && (image_rank < 0 || rank < image_rank)) {
                image_rank = rank;
                image_cluster = entry.first_cluster;
                image_size = entry.size;
            }
        }
    }
    if (image_rank >= 0 && !scan->walk_only) {
        give_folder_image(scan->index, first_track, image_cluster, image_size);
    }
}

static void swap_bytes(uint8_t *a, uint8_t *b, size_t size)
{
    for (size_t index = 0; index < size; index++) {
        uint8_t swap = a[index];
        a[index] = b[index];
        b[index] = swap;
    }
}

static void sift_down(uint8_t *base, size_t size, int root, int count, Compare compare,
                      const LibraryIndex *index)
{
    for (;;) {
        int child = root * 2 + 1;
        if (child >= count) {
            return;
        }
        if (child + 1 < count &&
            compare(base + (size_t)child * size, base + (size_t)(child + 1) * size, index) < 0) {
            child++;
        }
        if (compare(base + (size_t)root * size, base + (size_t)child * size, index) >= 0) {
            return;
        }
        swap_bytes(base + (size_t)root * size, base + (size_t)child * size, size);
        root = child;
    }
}

static void heap_sort(void *items, int count, size_t size, Compare compare,
                      const LibraryIndex *index)
{
    uint8_t *base = items;
    for (int root = count / 2 - 1; root >= 0; root--) {
        sift_down(base, size, root, count, compare, index);
    }
    for (int end = count - 1; end > 0; end--) {
        swap_bytes(base, base + (size_t)end * size, size);
        sift_down(base, size, 0, end, compare, index);
    }
}

static int compare_names(const void *a, const void *b, const LibraryIndex *index)
{
    return compare_text(index_text(index, ((const IndexName *)a)->text),
                        index_text(index, ((const IndexName *)b)->text));
}

static int compare_albums(const void *a, const void *b, const LibraryIndex *index)
{
    const IndexAlbum *first = a;
    const IndexAlbum *second = b;
    int order = compare_text(index_text(index, first->title), index_text(index, second->title));
    return order != 0 ? order : first->artist - second->artist;
}

static int compare_tracks(const void *a, const void *b, const LibraryIndex *index)
{
    const IndexTrack *first = a;
    const IndexTrack *second = b;
    if (first->album != second->album) {
        return first->album - second->album;
    }
    if (first->disc != second->disc) {
        return first->disc - second->disc;
    }
    if (first->number != second->number) {
        return first->number - second->number;
    }
    return compare_text(index_title(index, first->title), index_title(index, second->title));
}

static void name_map(const IndexName *names, int count, uint16_t *map)
{
    for (int position = 0; position < count; position++) {
        map[names[position].original] = (uint16_t)position;
    }
}

static void sort_names(LibraryIndex *index)
{
    static uint16_t artist_map[INDEX_MAX_ARTISTS];
    static uint16_t genre_map[INDEX_MAX_GENRES];
    heap_sort(index->artists, index->artist_count, sizeof index->artists[0], compare_names, index);
    heap_sort(index->genres, index->genre_count, sizeof index->genres[0], compare_names, index);
    name_map(index->artists, index->artist_count, artist_map);
    name_map(index->genres, index->genre_count, genre_map);
    for (int position = 0; position < index->album_count; position++) {
        IndexAlbum *album = &index->albums[position];
        album->artist = artist_map[album->artist];
        album->genre = album->genre == INDEX_NO_GENRE ? INDEX_NO_GENRE : (uint8_t)genre_map[album->genre];
    }
}

static void sort_albums_and_tracks(LibraryIndex *index)
{
    static uint16_t album_map[INDEX_MAX_ALBUMS];
    heap_sort(index->albums, index->album_count, sizeof index->albums[0], compare_albums, index);
    for (int position = 0; position < index->album_count; position++) {
        album_map[index->albums[position].original] = (uint16_t)position;
        index->albums[position].original = (uint16_t)position;
        index->albums[position].track_count = 0;
    }
    for (int position = 0; position < index->track_count; position++) {
        index->tracks[position].album = album_map[index->tracks[position].album];
    }
    heap_sort(index->tracks, index->track_count, sizeof index->tracks[0], compare_tracks, index);
    for (int position = index->track_count - 1; position >= 0; position--) {
        IndexAlbum *album = &index->albums[index->tracks[position].album];
        album->first_track = (uint16_t)position;
        album->track_count++;
    }
}

static uint32_t walk(LibraryIndex *index, Fat *fat, IndexProgress progress, void *context)
{
    Scan *scan = &scan_state;
    scan->index = index;
    scan->fat = fat;
    scan->progress = progress;
    scan->context = context;
    scan->signature = SIGNATURE_SEED;
    scan->walk_only = index == NULL;
    scan->path_length = 0;
    scan->path_overflow = 0;
    scan->pending_count = 0;
    FatEntry root;
    if (fat_find(fat, "/", &root)) {
        root.name[0] = '\0';
        scan_folder(scan, &root, 0);
    }
    return scan->signature;
}

static int track_of_file(const LibraryIndex *index, const FatEntry *entry)
{
    for (int track = 0; track < index->track_count; track++) {
        if (index->tracks[track].first_cluster == entry->first_cluster &&
            index->tracks[track].size == entry->size) {
            return track;
        }
    }
    return -1;
}

static bool find_song(Scan *scan, const char *folder, const char *line, FatEntry *entry)
{
    return playlist_resolve(folder, line, scan->path, PATH_BYTES) &&
           fat_find(scan->fat, scan->path, entry) && !entry->is_directory;
}

static void add_playlist_line(Scan *scan, IndexPlaylist *list, const char *folder, const char *line)
{
    LibraryIndex *index = scan->index;
    FatEntry entry;
    const char *base = playlist_base_name(line);
    if (!find_song(scan, folder, line, &entry) &&
        (base == line || !find_song(scan, folder, base, &entry))) {
        return;
    }
    int track = track_of_file(index, &entry);
    uint32_t taken = index->pool_used + shared_bytes(index, index->titles_used);
    if (track < 0 || list->count >= INDEX_PLAYLIST_SONGS) {
        return;
    }
    if (taken > index->pool_size || index->pool_size - taken < 2) {
        index->truncated = true;
        return;
    }
    index->pool[index->pool_used++] = (char)(track & 0xFF);
    index->pool[index->pool_used++] = (char)(track >> 8);
    list->count++;
}

static void read_playlist(Scan *scan, const PendingPlaylist *pending, IndexPlaylist *list)
{
    static PlaylistReader reader;
    FatEntry file = {.size = pending->size, .first_cluster = pending->first_cluster,
                     .contiguous = pending->contiguous};
    const char *folder = index_text(scan->index, pending->folder);
    uint32_t size = pending->size < PLAYLIST_MAX_BYTES ? pending->size : PLAYLIST_MAX_BYTES;
    playlist_reader_init(&reader);
    for (uint32_t offset = 0; offset < size;) {
        uint32_t wanted = size - offset < WINDOW_BYTES ? size - offset : WINDOW_BYTES;
        uint32_t got = fat_read(scan->fat, &file, offset, window, wanted);
        if (got == 0) {
            return;
        }
        for (uint32_t index = 0; index < got; index++) {
            if (playlist_reader_feed(&reader, window[index])) {
                add_playlist_line(scan, list, folder, reader.line);
            }
        }
        offset += got;
    }
    if (playlist_reader_finish(&reader)) {
        add_playlist_line(scan, list, folder, reader.line);
    }
}

static int compare_playlists(const void *a, const void *b, const LibraryIndex *index)
{
    return compare_text(index_text(index, ((const IndexPlaylist *)a)->name),
                        index_text(index, ((const IndexPlaylist *)b)->name));
}

static void resolve_playlists(Scan *scan)
{
    LibraryIndex *index = scan->index;
    for (int number = 0; number < scan->pending_count; number++) {
        IndexPlaylist list = {scan->pending[number].name, index->pool_used, 0};
        read_playlist(scan, &scan->pending[number], &list);
        if (list.count > 0) {
            index->playlists[index->playlist_count++] = list;
        }
    }
    heap_sort(index->playlists, index->playlist_count, sizeof index->playlists[0],
              compare_playlists, index);
}

int index_playlist_track(const LibraryIndex *index, int playlist, int position)
{
    if (playlist < 0 || playlist >= index->playlist_count || position < 0) {
        return -1;
    }
    const IndexPlaylist *list = &index->playlists[playlist];
    uint32_t offset = list->entries + (uint32_t)position * 2u;
    if ((uint32_t)position >= list->count || offset + 2 > index->pool_used || offset + 2 < offset) {
        return -1;
    }
    int track = (uint8_t)index->pool[offset] | (uint8_t)index->pool[offset + 1] << 8;
    return track < index->track_count ? track : -1;
}

uint32_t index_signature(Fat *fat)
{
    return walk(NULL, fat, NULL, NULL);
}

void index_build(LibraryIndex *index, Fat *fat, IndexProgress progress, void *context)
{
    index->track_count = 0;
    index->album_count = 0;
    index->artist_count = 0;
    index->genre_count = 0;
    index->playlist_count = 0;
    index->pool_used = 0;
    index->titles_used = 0;
    index->files_seen = 0;
    index->truncated = false;
    index->signature = walk(index, fat, progress, context);
    sort_names(index);
    sort_albums_and_tracks(index);
    resolve_playlists(&scan_state);
}
