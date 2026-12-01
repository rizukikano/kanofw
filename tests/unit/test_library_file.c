#include <string.h>

#include "check.h"
#include "library_file.h"

enum {
    DISK_SECTORS = 64,
    POOL_BYTES = 4096,
    TRACKS = 150,
    TITLE_BYTES = 6000,
    TITLES_USED = 2700
};

static uint8_t disk[DISK_SECTORS * LIBRARY_SECTOR_BYTES];
static int writes;
static int fail_write_at;
static IndexTrack tracks_a[INDEX_MAX_TRACKS];
static IndexTrack tracks_b[INDEX_MAX_TRACKS];
static char pool_a[POOL_BYTES];
static char pool_b[POOL_BYTES];
static char titles_a[TITLE_BYTES];
static LibraryIndex first;
static LibraryIndex second;

static bool read_sector(void *context, uint32_t sector, void *buffer)
{
    (void)context;
    memcpy(buffer, disk + sector * LIBRARY_SECTOR_BYTES, LIBRARY_SECTOR_BYTES);
    return true;
}

static bool write_sector(void *context, uint32_t sector, const void *buffer)
{
    (void)context;
    if (writes++ == fail_write_at) {
        return false;
    }
    memcpy(disk + sector * LIBRARY_SECTOR_BYTES, buffer, LIBRARY_SECTOR_BYTES);
    return true;
}

static LibraryDevice device(uint32_t sectors)
{
    return (LibraryDevice){read_sector, write_sector, NULL, sectors};
}

static void fill_library(void)
{
    memset(&first, 0, sizeof first);
    memset(&second, 0, sizeof second);
    memset(disk, 0xEE, sizeof disk);
    writes = 0;
    fail_write_at = -1;
    first.tracks = tracks_a;
    first.pool = pool_a;
    first.pool_size = POOL_BYTES;
    second.tracks = tracks_b;
    second.pool = pool_b;
    second.pool_size = POOL_BYTES;
    first.track_count = TRACKS;
    first.album_count = 37;
    first.artist_count = 11;
    first.genre_count = 5;
    first.pool_used = 3001;
    first.titles = titles_a;
    first.titles_size = TITLE_BYTES;
    first.titles_used = TITLES_USED;
    for (int index = 0; index < TITLE_BYTES; index++) {
        titles_a[index] = (char)(index % 18 == 17 ? 0 : 'a' + index % 23);
    }
    titles_a[TITLE_BYTES - 1] = 0;
    first.files_seen = 160;
    first.truncated = true;
    for (int index = 0; index < TRACKS; index++) {
        tracks_a[index] = (IndexTrack){.first_cluster = 1000u + (uint32_t)index,
                                       .size = 77u * (uint32_t)index,
                                       .album = (uint16_t)(index % 37),
                                       .seconds = (uint16_t)(index + 3),
                                       .title = (uint32_t)index * 20u,
                                       .number = (uint32_t)index % 99u,
                                       .disc = 1,
                                       .format = (uint32_t)index % 3u,
                                       .contiguous = (uint32_t)index & 1u};
    }
    for (int index = 0; index < 37; index++) {
        first.albums[index] = (IndexAlbum){(uint32_t)index * 9u, (uint16_t)(index % 11),
                                           (uint16_t)(index * 4), 4, (uint16_t)(1980 + index),
                                           (uint16_t)(index * 31), (uint8_t)(index % 5),
                                           500u + (uint32_t)index, 9000u + (uint32_t)index};
    }
    for (int index = 0; index < 11; index++) {
        first.artists[index] = (IndexName){(uint32_t)index * 7u, (uint16_t)index};
    }
    for (int index = 0; index < 5; index++) {
        first.genres[index] = (IndexName){(uint32_t)index * 3u, (uint16_t)index};
    }
    for (int index = 0; index < POOL_BYTES; index++) {
        pool_a[index] = (char)(index * 13 + 5);
    }
}

static void a_stored_library_loads_back_identically(void)
{
    fill_library();
    LibraryDevice card = device(DISK_SECTORS);
    CHECK(library_file_store(&first, 0xABCD1234u, &card));
    CHECK(library_file_load(&second, 0xABCD1234u, &card));
    CHECK_EQ(second.track_count, TRACKS);
    CHECK_EQ(second.album_count, 37);
    CHECK_EQ(second.artist_count, 11);
    CHECK_EQ(second.genre_count, 5);
    CHECK_EQ(second.pool_used, 3001);
    CHECK_EQ(second.files_seen, 160);
    CHECK(second.truncated);
    CHECK_EQ(second.signature, 0xABCD1234u);
    CHECK(memcmp(tracks_a, tracks_b, TRACKS * sizeof tracks_a[0]) == 0);
    CHECK(memcmp(first.albums, second.albums, 37 * sizeof first.albums[0]) == 0);
    CHECK(memcmp(first.artists, second.artists, 11 * sizeof first.artists[0]) == 0);
    CHECK(memcmp(first.genres, second.genres, 5 * sizeof first.genres[0]) == 0);
    CHECK(memcmp(pool_a, pool_b, 3001) == 0);
    CHECK(second.titles == NULL);
    CHECK_EQ(second.titles_used, TITLES_USED);
    char text[32];
    for (uint32_t title = TITLE_BYTES - TITLES_USED; title < TITLE_BYTES; title += 7) {
        CHECK(library_file_title(&second, &card, title, text, sizeof text));
        CHECK(strcmp(text, titles_a + title) == 0);
    }
    CHECK(library_file_title(&second, &card, TITLE_BYTES - TITLES_USED, text, 4));
    CHECK_EQ(strlen(text), 3);
    CHECK(strncmp(text, titles_a + TITLE_BYTES - TITLES_USED, 3) == 0);
    CHECK(!library_file_title(&second, &card, TITLE_BYTES - TITLES_USED - 1, text, sizeof text));
    CHECK(!library_file_title(&second, &card, TITLE_BYTES, text, sizeof text));
    CHECK_EQ(text[0], 0);
}

static void a_changed_card_or_an_empty_file_is_not_loaded(void)
{
    fill_library();
    LibraryDevice card = device(DISK_SECTORS);
    CHECK(!library_file_load(&second, 0xABCD1234u, &card));
    memset(disk, 0, sizeof disk);
    CHECK(!library_file_load(&second, 0, &card));
    CHECK(library_file_store(&first, 0xABCD1234u, &card));
    CHECK(!library_file_load(&second, 0xABCD1235u, &card));
    CHECK(library_file_load(&second, 0xABCD1234u, &card));
}

static void any_damaged_byte_is_caught(void)
{
    fill_library();
    LibraryDevice card = device(DISK_SECTORS);
    CHECK(library_file_store(&first, 7, &card));
    uint32_t payload = TRACKS * sizeof(IndexTrack) + 37 * sizeof(IndexAlbum) +
                       16 * sizeof(IndexName) + 3001 + TITLES_USED;
    for (uint32_t offset = LIBRARY_SECTOR_BYTES; offset < LIBRARY_SECTOR_BYTES + payload;
         offset += 97) {
        disk[offset] ^= 0x40;
        CHECK(!library_file_load(&second, 7, &card));
        disk[offset] ^= 0x40;
    }
    for (uint32_t offset = 0; offset < 56; offset++) {
        disk[offset] ^= 0x01;
        CHECK(!library_file_load(&second, 7, &card));
        disk[offset] ^= 0x01;
    }
    CHECK(library_file_load(&second, 7, &card));
}

static void a_file_that_is_too_small_is_refused_without_writing_past_it(void)
{
    fill_library();
    LibraryDevice small = device(5);
    CHECK(!library_file_store(&first, 7, &small));
    for (uint32_t offset = 5 * LIBRARY_SECTOR_BYTES; offset < sizeof disk; offset++) {
        if (disk[offset] != 0xEE) {
            CHECK(false);
            break;
        }
    }
    CHECK(!library_file_load(&second, 7, &small));
    LibraryDevice none = device(0);
    CHECK(!library_file_store(&first, 7, &none));
    CHECK(!library_file_load(&second, 7, &none));
}

static void an_interrupted_save_leaves_nothing_loadable(void)
{
    fill_library();
    LibraryDevice card = device(DISK_SECTORS);
    CHECK(library_file_store(&first, 7, &card));
    int total = writes;
    for (int stop = 0; stop < total; stop++) {
        tracks_a[0].size++;
        pool_a[0]++;
        writes = 0;
        fail_write_at = stop;
        CHECK(!library_file_store(&first, 8, &card));
        CHECK(!library_file_load(&second, 8, &card));
        CHECK(!library_file_load(&second, 7, &card) || stop == 0);
    }
    writes = 0;
    fail_write_at = -1;
    CHECK(library_file_store(&first, 8, &card));
    CHECK(library_file_load(&second, 8, &card));
}

static void counts_larger_than_this_firmware_holds_are_refused(void)
{
    fill_library();
    LibraryDevice card = device(DISK_SECTORS);
    first.pool_used = 100;
    CHECK(library_file_store(&first, 7, &card));
    second.pool_size = 99;
    CHECK(!library_file_load(&second, 7, &card));
    second.pool_size = 100;
    CHECK(library_file_load(&second, 7, &card));
}

int main(void)
{
    a_stored_library_loads_back_identically();
    a_changed_card_or_an_empty_file_is_not_loaded();
    any_damaged_byte_is_caught();
    a_file_that_is_too_small_is_refused_without_writing_past_it();
    an_interrupted_save_leaves_nothing_loadable();
    counts_larger_than_this_firmware_holds_are_refused();
    return check_report();
}
