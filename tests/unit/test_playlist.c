#include <string.h>

#include "check.h"
#include "playlist.h"

static int lines_of(const char *text, size_t length, char found[][PLAYLIST_LINE_BYTES], int capacity)
{
    PlaylistReader reader;
    int count = 0;
    playlist_reader_init(&reader);
    for (size_t index = 0; index <= length; index++) {
        bool ready = index < length ? playlist_reader_feed(&reader, (uint8_t)text[index])
                                    : playlist_reader_finish(&reader);
        if (ready && count < capacity) {
            strcpy(found[count++], reader.line);
        }
    }
    return count;
}

static void comments_blank_lines_and_line_endings(void)
{
    static const char TEXT[] = "#EXTM3U\r\n#EXTINF:123,Artist - Song\r\n01 Song.flac\r\n\r\n"
                               "  sub/02 Other.mp3  \n\n# note\nlast.wav";
    char found[8][PLAYLIST_LINE_BYTES];
    CHECK_EQ(lines_of(TEXT, sizeof TEXT - 1, found, 8), 3);
    CHECK(strcmp(found[0], "01 Song.flac") == 0);
    CHECK(strcmp(found[1], "sub/02 Other.mp3") == 0);
    CHECK(strcmp(found[2], "last.wav") == 0);
}

static void a_byte_order_mark_is_skipped_only_at_the_start(void)
{
    static const char TEXT[] = "\xEF\xBB\xBF" "caf\xC3\xA9.flac\n\xEF\xBB\xBFsecond.flac\n";
    char found[4][PLAYLIST_LINE_BYTES];
    CHECK_EQ(lines_of(TEXT, sizeof TEXT - 1, found, 4), 2);
    CHECK(strcmp(found[0], "caf\xC3\xA9.flac") == 0);
    CHECK(strcmp(found[1], "\xEF\xBB\xBFsecond.flac") == 0);
    static const char PLAIN[] = "\xEF" "odd.flac\n";
    CHECK_EQ(lines_of(PLAIN, sizeof PLAIN - 1, found, 4), 1);
    CHECK(strcmp(found[0], "odd.flac") == 0);
}

static void overlong_and_binary_lines_are_dropped_and_reading_continues(void)
{
    static char text[1200];
    memset(text, 'a', 600);
    text[600] = '\n';
    memcpy(text + 601, "ok.flac\n", 8);
    text[609] = 'b';
    text[610] = 0;
    text[611] = 'c';
    text[612] = '\n';
    memcpy(text + 613, "end.flac", 8);
    char found[4][PLAYLIST_LINE_BYTES];
    CHECK_EQ(lines_of(text, 621, found, 4), 2);
    CHECK(strcmp(found[0], "ok.flac") == 0);
    CHECK(strcmp(found[1], "end.flac") == 0);
    memset(text, 'z', 255);
    text[255] = '\n';
    CHECK_EQ(lines_of(text, 256, found, 4), 1);
    CHECK_EQ(strlen(found[0]), 255);
}

static void paths_resolve_against_the_playlist_folder(void)
{
    char out[64];
    CHECK(playlist_resolve("/Music/Album", "01 Song.flac", out, sizeof out));
    CHECK(strcmp(out, "/Music/Album/01 Song.flac") == 0);
    CHECK(playlist_resolve("/Music/Album", "..\\Other\\.\\a.mp3", out, sizeof out));
    CHECK(strcmp(out, "/Music/Other/a.mp3") == 0);
    CHECK(playlist_resolve("", "a.mp3", out, sizeof out));
    CHECK(strcmp(out, "/a.mp3") == 0);
    CHECK(playlist_resolve("/Music/Album", "/Top/b.flac", out, sizeof out));
    CHECK(strcmp(out, "/Top/b.flac") == 0);
    CHECK(playlist_resolve("/Music/Album", "D:\\Music\\x.flac", out, sizeof out));
    CHECK(strcmp(out, "/Music/x.flac") == 0);
    CHECK(playlist_resolve("/Music", "sub//c.flac", out, sizeof out));
    CHECK(strcmp(out, "/Music/sub/c.flac") == 0);
    CHECK(playlist_resolve("/A/B", "../../c.flac", out, sizeof out));
    CHECK(strcmp(out, "/c.flac") == 0);
}

static void paths_that_leave_the_card_or_do_not_fit_are_refused(void)
{
    char out[16];
    CHECK(!playlist_resolve("/A", "../../c.flac", out, sizeof out));
    CHECK(!playlist_resolve("", "..", out, sizeof out));
    CHECK(!playlist_resolve("/A", "..", out, sizeof out));
    CHECK(!playlist_resolve("/A", ".", out, 1));
    CHECK(playlist_resolve("", "12345678901234", out, sizeof out));
    CHECK(strcmp(out, "/12345678901234") == 0);
    CHECK(!playlist_resolve("", "123456789012345", out, sizeof out));
    CHECK(!playlist_resolve("/1234567890", "abcdef", out, sizeof out));
    char guard[20];
    memset(guard, 0x55, sizeof guard);
    CHECK(!playlist_resolve("/aaaaaaaa", "bbbbbbbbbbbbbbbbbbbb", guard, 12));
    for (int index = 12; index < 20; index++) {
        CHECK_EQ(guard[index], 0x55);
    }
}

static void base_name_is_the_part_after_the_last_separator(void)
{
    CHECK(strcmp(playlist_base_name("D:\\Music\\Album\\01.flac"), "01.flac") == 0);
    CHECK(strcmp(playlist_base_name("a/b/c.mp3"), "c.mp3") == 0);
    CHECK(strcmp(playlist_base_name("plain.wav"), "plain.wav") == 0);
    CHECK(strcmp(playlist_base_name("ends/"), "") == 0);
}

int main(void)
{
    comments_blank_lines_and_line_endings();
    a_byte_order_mark_is_skipped_only_at_the_start();
    overlong_and_binary_lines_are_dropped_and_reading_continues();
    paths_resolve_against_the_playlist_folder();
    paths_that_leave_the_card_or_do_not_fit_are_refused();
    base_name_is_the_part_after_the_last_separator();
    return check_report();
}
