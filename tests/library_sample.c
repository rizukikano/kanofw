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
    {"Midnight Circuit", 0, 3, 2023, RGB565(0x5B, 0x2C, 0x9E), RGB565(0x0E, 0x1A, 0x4D), 0, 6},
    {"Paper Lanterns", 1, 0, 2021, RGB565(0xF2, 0x8C, 0x5A), RGB565(0x8E, 0x2B, 0x52), 6, 5},
    {"\xE5\xA4\x9C\xE3\x81\xAB\xE9\xA7\x86\xE3\x81\x91\xE3\x82\x8B", 2, 1, 2019, RGB565(0x2E, 0x6E, 0x8E), RGB565(0x12, 0x26, 0x33), 11, 6},
    {"Blue Hour Sessions", 3, 2, 2018, RGB565(0x1F, 0x4E, 0x9C), RGB565(0x0B, 0x13, 0x2B), 17, 5},
    {"Concrete Gardens", 4, 4, 2022, RGB565(0x7C, 0x9A, 0x3D), RGB565(0x24, 0x33, 0x14), 22, 6},
    {"Nocturnes for Rain", 5, 5, 2020, RGB565(0x6D, 0x5D, 0x8C), RGB565(0x1D, 0x18, 0x2B), 28, 5},
    {"Golden Static", 0, 3, 2020, RGB565(0xE0, 0xA8, 0x2E), RGB565(0x6B, 0x2E, 0x0F), 33, 5},
    {"Wildflower Avenue", 1, 0, 2024, RGB565(0xE5, 0x6B, 0x8E), RGB565(0x3D, 0x7A, 0x6A), 38, 6},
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
    return (Track){TRACKS[index].album, TRACKS[index].number, TRACKS[index].seconds};
}

const char *library_track_title(int index)
{
    return TRACKS[index].title;
}

uint32_t library_track_id(int index)
{
    return (uint32_t)index + 1;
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

bool library_cover(int album, bool large, Cover *cover)
{
    enum { SMALL = 52, LARGE = 112 };
    static uint16_t small[SMALL * SMALL];
    static uint16_t big[LARGE * LARGE];
    if (album != 1 && album != 4) {
        return false;
    }
    int side = large ? LARGE : SMALL;
    uint16_t *pixels = large ? big : small;
    for (int y = 0; y < side; y++) {
        for (int x = 0; x < side; x++) {
            int ring = ((x - side / 2) * (x - side / 2) + (y - side / 2) * (y - side / 2)) * 64 /
                       (side * side);
            pixels[y * side + x] = RGB565(40 + x * 200 / side, 30 + ring * 12, 220 - y * 180 / side);
        }
    }
    *cover = (Cover){pixels, side};
    return true;
}
