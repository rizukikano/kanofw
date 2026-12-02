#include <string.h>

#include "gfx.h"
#include "library.h"

static const char *const ARTISTS[] = {
    "Neon Harbor", "Mira Sol", "\xE3\x83\xA8\xE3\x83\xAB\xE3\x82\xB7\xE3\x82\xAB", "Ellis Trio", "Kofi Vale", "Aria Lenz",
};

static const char *const GENRES[] = {"Pop", "Rock", "Jazz", "Electronic", "Hip-Hop", "Classical"};

static const uint16_t GENRE_COLORS[] = {
    RGB565(0xF0, 0x62, 0x92), RGB565(0xE5, 0x39, 0x35), RGB565(0xFF, 0xB3, 0x00),
    RGB565(0x29, 0xB6, 0xF6), RGB565(0x9C, 0xCC, 0x65), RGB565(0xB3, 0x9D, 0xDB),
};

static const Album ALBUMS[] = {
    {"Midnight Circuit", 0, 3, 2023, RGB565(0x5B, 0x2C, 0x9E), 0, 6},
    {"Paper Lanterns", 1, 0, 2021, RGB565(0xF2, 0x8C, 0x5A), 6, 5},
    {"\xE5\xA4\x9C\xE3\x81\xAB\xE9\xA7\x86\xE3\x81\x91\xE3\x82\x8B", 2, 1, 2019, RGB565(0x2E, 0x6E, 0x8E), 11, 6},
    {"Blue Hour Sessions", 3, 2, 2018, RGB565(0x1F, 0x4E, 0x9C), 17, 5},
    {"Concrete Gardens", 4, 4, 2022, RGB565(0x7C, 0x9A, 0x3D), 22, 6},
    {"Nocturnes for Rain", 5, 5, 2020, RGB565(0x6D, 0x5D, 0x8C), 28, 5},
    {"Golden Static", 0, 3, 2020, RGB565(0xE0, 0xA8, 0x2E), 33, 5},
    {"Wildflower Avenue", 1, 0, 2024, RGB565(0xE5, 0x6B, 0x8E), 38, 6},
};

typedef struct SampleTrack {
    const char *title;
    uint16_t album;
    uint8_t number;
    uint16_t seconds;
} SampleTrack;

static const SampleTrack TRACKS[] = {
    {"Afterglow", 0, 1, 214},
    {"Signal Lost", 0, 2, 198},
    {"Chrome Rain", 0, 3, 241},
    {"Night Drive", 0, 4, 263},
    {"Static Hearts", 0, 5, 187},
    {"Neon Lullaby", 0, 6, 305},
    {"Paper Lanterns", 1, 1, 203},
    {"Sunday Mornings", 1, 2, 176},
    {"Make It Last", 1, 3, 219},
    {"Golden Hour", 1, 4, 194},
    {"Letters Home", 1, 5, 232},
    {"\xE8\x8A\xB1\xE3\x81\xAB\xE4\xBA\xA1\xE9\x9C\x8A", 2, 1, 256},
    {"\xEB\xB0\xA4\xED\x8E\xB8\xEC\xA7\x80 (Through the Night)", 2, 2, 221},
    {"\xD0\x93\xD1\x80\xD1\x83\xD0\xBF\xD0\xBF\xD0\xB0 \xD0\xBA\xD1\x80\xD0\xBE\xD0\xB2\xD0\xB8", 2, 3, 248},
    {"\xE5\x91\xA8\xE6\x9D\xB0\xE5\x80\xAB \xE4\xB8\x83\xE9\x87\x8C\xE9\xA6\x99 \xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x89\xE3\x83\xAB \xE3\x81\x8E\xE3\x82\x85\xE3\x81\xA3\xE3\x81\xA8", 2, 4, 199},
    {"Coastline", 2, 5, 274},
    {"The Long Way Back", 2, 6, 312},
    {"Blue Hour", 3, 1, 345},
    {"Smoke & Velvet", 3, 2, 289},
    {"Late Train", 3, 3, 301},
    {"Café Noir", 3, 4, 267},
    {"Moonlit Standard", 3, 5, 322},
    {"Concrete Gardens", 4, 1, 201},
    {"Rooftop Prayers", 4, 2, 189},
    {"Block Party", 4, 3, 175},
    {"Daydreamer", 4, 4, 208},
    {"Northside", 4, 5, 196},
    {"Window Seat", 4, 6, 223},
    {"Nocturne No. 1", 5, 1, 284},
    {"Rain Étude", 5, 2, 241},
    {"Still Water", 5, 3, 362},
    {"Nocturne No. 2", 5, 4, 299},
    {"Elegy", 5, 5, 403},
    {"Golden Static", 6, 1, 226},
    {"Tape Hiss", 6, 2, 192},
    {"Sundown FM", 6, 3, 247},
    {"Overdrive", 6, 4, 211},
    {"Fade Out", 6, 5, 278},
    {"Wildflower Avenue", 7, 1, 198},
    {"Fireflies", 7, 2, 183},
    {"Corner Café", 7, 3, 205},
    {"Summer Rain", 7, 4, 221},
    {"Bicycle", 7, 5, 167},
    {"Goodnight, City", 7, 6, 254},
};

#define COUNT(array) ((int)(sizeof(array) / sizeof((array)[0])))

int library_album_count(void)
{
    return COUNT(ALBUMS);
}

Album library_album(int index)
{
    return ALBUMS[index];
}

uint32_t library_name_memory_free(void)
{
    return 41 * 1024;
}

int library_playlist_count(void)
{
    return 2;
}

const char *library_playlist_name(int playlist)
{
    return playlist == 0 ? "Late night" : "Road trip";
}

int library_playlist_size(int playlist)
{
    return playlist == 0 ? 4 : 6;
}

int library_playlist_track(int playlist, int position)
{
    return (playlist * 9 + position * 5) % COUNT(TRACKS);
}

int library_track_count(void)
{
    return COUNT(TRACKS);
}

Track library_track(int index)
{
    bool lossy = TRACKS[index].album % 2 == 1;
    return (Track){TRACKS[index].album, TRACKS[index].number, TRACKS[index].seconds,
                   (uint8_t)(lossy ? 2 : 1), (uint16_t)(lossy ? 256 : 910)};
}

const char *library_track_title(int index)
{
    return TRACKS[index].title;
}

uint32_t library_track_id(int index)
{
    return (uint32_t)index + 1;
}

int library_artist_album_count(int artist)
{
    int count = 0;
    for (int album = 0; album < library_album_count(); album++) {
        count += library_album(album).artist == artist;
    }
    return count;
}

int library_artist_count(void)
{
    return COUNT(ARTISTS);
}

const char *library_artist(int index)
{
    return ARTISTS[index];
}

int library_genre_count(void)
{
    return COUNT(GENRES);
}

const char *library_genre(int index)
{
    return GENRES[index];
}

uint16_t library_genre_color(int index)
{
    return GENRE_COLORS[index];
}

typedef struct Disc {
    int x;
    int y;
    int radius;
    uint8_t rgb[3];
} Disc;

typedef struct Art {
    uint8_t sky[3];
    uint8_t ground[3];
    Disc discs[2];
} Art;

static void paint_disc(uint8_t *rgb, const Disc *disc, int x, int y)
{
    int distance = (x - disc->x) * (x - disc->x) + (y - disc->y) * (y - disc->y);
    int edge = (disc->radius * disc->radius - distance) * 128 / disc->radius + 128;
    int alpha = edge < 0 ? 0 : edge > 256 ? 256 : edge;
    for (int channel = 0; channel < 3; channel++) {
        rgb[channel] = (uint8_t)(rgb[channel] + (disc->rgb[channel] - rgb[channel]) * alpha / 256);
    }
}

bool library_cover(int album, Cover *cover)
{
    enum { SIDE = 240, HORIZON = 184 };
    static const Art ARTS[2] = {
        {{0x2B, 0x1B, 0x3A}, {0x14, 0x0E, 0x1E},
         {{150, 100, 62, {0xF2, 0x8C, 0x5A}}, {84, 150, 28, {0xFF, 0xE2, 0xB0}}}},
        {{0xDD, 0xE5, 0xC8}, {0x8E, 0x96, 0x86},
         {{96, 104, 70, {0x7C, 0x9A, 0x3D}}, {168, 150, 34, {0x3D, 0x4A, 0x2A}}}},
    };
    static uint16_t pixels[SIDE * SIDE];
    if (album != 1 && album != 4) {
        return false;
    }
    const Art *art = &ARTS[album == 4];
    for (int y = 0; y < SIDE; y++) {
        for (int x = 0; x < SIDE; x++) {
            uint8_t rgb[3];
            memcpy(rgb, art->sky, sizeof rgb);
            paint_disc(rgb, &art->discs[0], x, y);
            paint_disc(rgb, &art->discs[1], x, y);
            if (y >= HORIZON) {
                memcpy(rgb, art->ground, sizeof rgb);
            }
            pixels[y * SIDE + x] = RGB565(rgb[0], rgb[1], rgb[2]);
        }
    }
    *cover = (Cover){pixels, SIDE};
    return true;
}
