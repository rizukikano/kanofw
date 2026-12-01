#include "storage_test.h"

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "extra_ram.h"
#include "fat.h"
#include "format.h"
#include "keys.h"
#include "lcd.h"
#include "sdmmc.h"
#include "tags.h"
#include "timing.h"

#define COLOR_BACKGROUND 0x0000u
#define COLOR_BANNER 0x2104u
#define COLOR_TEXT 0xFFFFu
#define COLOR_DIM 0xAD55u
#define COLOR_GOOD 0x07E0u
#define COLOR_BAD 0xF800u

enum {
    MARGIN = 8,
    LINE = 19,
    FIRST_LINE = 34,
    LIST_LINES = 3,
    SPEED_SECTORS = 8,
    SPEED_ROUNDS = 256,
    SEARCH_DEPTH = 3,
    POWER_OFF_HOLD_MS = 1500
};

typedef struct FileSource {
    Fat *fat;
    FatEntry entry;
} FileSource;

static Fat fat;
static uint8_t speed_buffer[SPEED_SECTORS * FAT_SECTOR_SIZE];
static TrackTags tags;
static int line;

static const char *const FAILURES[] = {"ok", "reset", "power-up", "identify", "address",
                                       "capacity", "select", "block length"};

static void say(const char *text, uint16_t color)
{
    lcd_draw_text(MARGIN, FIRST_LINE + line * LINE, text, color, COLOR_BACKGROUND);
    line++;
}

static void say_format(uint16_t color, const char *format, const char *a, unsigned b, unsigned c)
{
    char text[96];
    text_format(text, sizeof text, format, a, b, c);
    say(text, color);
}

static void show_card(const SdStatus *status)
{
    if (!status->present) {
        say("Card: not inserted", COLOR_BAD);
        return;
    }
    if (status->failure != SD_OK) {
        say_format(COLOR_BAD, "Card: failed at %s", FAILURES[status->failure], 0, 0);
        return;
    }
    uint32_t megabytes = status->card.sectors / 2048;
    say_format(COLOR_GOOD, "Card: %s, %u.%u GB", status->card.high_capacity ? "SDHC/XC" : "SDSC",
               megabytes / 1024, megabytes % 1024 * 10 / 1024);
    say_format(COLOR_DIM, "Bus: %s, CPU %u MHz", status->card.wide_bus ? "4-bit" : "1-bit",
               timing_core_mhz(), 0);
}

static void show_speed(void)
{
    uint32_t start = millis();
    for (uint32_t round = 0; round < SPEED_ROUNDS; round++) {
        if (!sdmmc_read(0, round * SPEED_SECTORS, SPEED_SECTORS, speed_buffer)) {
            say("Read test: failed", COLOR_BAD);
            return;
        }
    }
    uint32_t elapsed = millis() - start;
    uint32_t kilobytes_per_second = elapsed > 0 ? 1024u * 1000u / elapsed : 0;
    char text[64];
    text_format(text, sizeof text, "Read 1 MB in %u ms (%u KB/s)", (unsigned)elapsed,
                (unsigned)kilobytes_per_second);
    say(text, COLOR_DIM);
}

static void show_root(void)
{
    FatEntry root;
    FatDir dir;
    FatEntry entry;
    if (!fat_find(&fat, "/", &root) || !fat_open_dir(&fat, &root, &dir)) {
        return;
    }
    int shown = 0;
    while (fat_next(&fat, &dir, &entry) && shown < LIST_LINES) {
        if (entry.is_directory) {
            say_format(COLOR_TEXT, "[%s]", entry.name, 0, 0);
        } else {
            say_format(COLOR_TEXT, "%s  %u KB", entry.name, entry.size / 1024, 0);
        }
        shown++;
    }
    if (shown == 0) {
        say("(root folder is empty)", COLOR_DIM);
    }
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static bool ends_with(const char *name, const char *suffix)
{
    int name_length = 0;
    int suffix_length = 0;
    while (name[name_length] != '\0') {
        name_length++;
    }
    while (suffix[suffix_length] != '\0') {
        suffix_length++;
    }
    if (suffix_length > name_length) {
        return false;
    }
    for (int index = 0; index < suffix_length; index++) {
        if (lower(name[name_length - suffix_length + index]) != suffix[index]) {
            return false;
        }
    }
    return true;
}

static bool is_audio(const FatEntry *entry)
{
    return !entry->is_directory && (ends_with(entry->name, ".flac") ||
                                    ends_with(entry->name, ".mp3") || ends_with(entry->name, ".wav"));
}

static bool find_audio(const FatEntry *directory, int depth, FatEntry *found)
{
    FatDir dir;
    FatEntry entry;
    if (!fat_open_dir(&fat, directory, &dir)) {
        return false;
    }
    while (fat_next(&fat, &dir, &entry)) {
        if (is_audio(&entry)) {
            *found = entry;
            return true;
        }
        if (entry.is_directory && entry.name[0] != '.' && depth > 0 &&
            find_audio(&entry, depth - 1, found)) {
            return true;
        }
    }
    return false;
}

static bool read_file(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    FileSource *file = context;
    return fat_read(file->fat, &file->entry, offset, buffer, length) == length;
}

static void show_first_song(void)
{
    static const char *const FORMATS[] = {"?", "FLAC", "MP3", "WAV"};
    FatEntry root;
    FileSource file = {&fat, {.name = ""}};
    if (!fat_find(&fat, "/", &root) || !find_audio(&root, SEARCH_DEPTH, &file.entry)) {
        say("No FLAC/MP3/WAV found", COLOR_DIM);
        return;
    }
    ByteSource source = {read_file, &file, file.entry.size};
    uint32_t start = millis();
    bool known = tags_read(&source, &tags);
    uint32_t elapsed = millis() - start;
    say_format(COLOR_GOOD, "Song: %s", file.entry.name, 0, 0);
    if (!known) {
        say("Tags: not recognised", COLOR_BAD);
        return;
    }
    say_format(COLOR_TEXT, "%s", tags.title[0] != '\0' ? tags.title : "(no title)", 0, 0);
    say_format(COLOR_DIM, "%s", tags.artist[0] != '\0' ? tags.artist : "(no artist)", 0, 0);
    char text[96];
    text_format(text, sizeof text, "%s %u Hz, %u:%02u, cover %u KB, %u ms", FORMATS[tags.format],
                (unsigned)tags.sample_rate, (unsigned)(tags.duration_ms / 60000),
                (unsigned)(tags.duration_ms / 1000 % 60), (unsigned)(tags.picture_size / 1024),
                (unsigned)elapsed);
    say(text, COLOR_DIM);
}

static void show_extra_ram(void)
{
    say("Testing core 1 RAM (red = crash)", COLOR_DIM);
    ExtraRamTest test = extra_ram_test();
    line--;
    lcd_fill_rect(0, FIRST_LINE + line * LINE, LCD_WIDTH, LINE, COLOR_BACKGROUND);
    if (!test.powered) {
        say("Core 1 RAM: no power", COLOR_BAD);
    } else if (!test.works) {
        char text[48];
        text_format(text, sizeof text, "Core 1 RAM: bad at word %u",
                    (unsigned)((test.failed_at - EXTRA_RAM_BASE) / 4));
        say(text, COLOR_BAD);
    } else {
        say("Core 1 RAM: 384 KB OK", COLOR_GOOD);
    }
}

static void run_once(void)
{
    line = 0;
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BACKGROUND);
    lcd_fill_rect(0, 0, LCD_WIDTH, 28, COLOR_BANNER);
    lcd_draw_text(MARGIN, 6, "STORAGE TEST  (OK = retry)", COLOR_TEXT, COLOR_BANNER);
    SdStatus status = sdmmc_start();
    show_card(&status);
    if (!status.present || status.failure != SD_OK) {
        return;
    }
    show_speed();
    if (!fat_mount(&fat, (BlockDevice){sdmmc_read, 0})) {
        say("No FAT16/FAT32/exFAT volume", COLOR_BAD);
        return;
    }
    static const char *const KINDS[] = {"Volume: FAT16", "Volume: FAT32", "Volume: exFAT"};
    say(KINDS[fat.kind], COLOR_GOOD);
    show_root();
    show_first_song();
    show_extra_ram();
}

void storage_test_run(void)
{
    run_once();
    lcd_backlight(true);
    bool ok_was_down = true;
    uint32_t power_since = 0;
    bool power_armed = false;
    for (;;) {
        Keys keys = keys_poll();
        uint32_t now = millis();
        if (keys.ok && !ok_was_down) {
            run_once();
        }
        ok_was_down = keys.ok;
        if (!keys.power) {
            power_armed = true;
            power_since = now;
        } else if (power_armed && now - power_since >= POWER_OFF_HOLD_MS) {
            board_power_off();
        }
        delay_ms(5);
    }
}
