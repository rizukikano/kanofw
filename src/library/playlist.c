#include "playlist.h"

enum {
    MARK_BYTES = 3
};

static const uint8_t BYTE_ORDER_MARK[MARK_BYTES] = {0xEF, 0xBB, 0xBF};

void playlist_reader_init(PlaylistReader *reader)
{
    reader->length = 0;
    reader->mark_left = MARK_BYTES;
    reader->overflow = false;
    reader->line[0] = '\0';
}

static bool is_blank(char value)
{
    return value == ' ' || value == '\t' || value == '\r';
}

bool playlist_reader_finish(PlaylistReader *reader)
{
    while (reader->length > 0 && is_blank(reader->line[reader->length - 1])) {
        reader->length--;
    }
    reader->line[reader->length] = '\0';
    bool usable = !reader->overflow && reader->length > 0 && reader->line[0] != '#';
    reader->length = 0;
    reader->overflow = false;
    return usable;
}

bool playlist_reader_feed(PlaylistReader *reader, uint8_t byte)
{
    if (reader->mark_left > 0) {
        if (byte == BYTE_ORDER_MARK[MARK_BYTES - reader->mark_left]) {
            reader->mark_left--;
            return false;
        }
        reader->mark_left = 0;
    }
    if (byte == '\n') {
        return playlist_reader_finish(reader);
    }
    if (byte == 0 || reader->length >= PLAYLIST_LINE_BYTES - 1) {
        reader->overflow = true;
    } else if (reader->length > 0 || !is_blank((char)byte)) {
        reader->line[reader->length++] = (char)byte;
    }
    return false;
}

static bool is_separator(char value)
{
    return value == '/' || value == '\\';
}

const char *playlist_base_name(const char *line)
{
    const char *base = line;
    for (; *line != '\0'; line++) {
        base = is_separator(*line) ? line + 1 : base;
    }
    return base;
}

static bool has_drive(const char *line)
{
    char letter = (char)(line[0] | 0x20);
    return letter >= 'a' && letter <= 'z' && line[1] == ':';
}

static bool append_parts(char *out, uint32_t *length, uint32_t capacity, const char *text)
{
    while (*text != '\0') {
        const char *end = text;
        while (*end != '\0' && !is_separator(*end)) {
            end++;
        }
        uint32_t size = (uint32_t)(end - text);
        if (size == 2 && text[0] == '.' && text[1] == '.') {
            if (*length == 0) {
                return false;
            }
            while (out[--*length] != '/') {
            }
        } else if (size > 0 && !(size == 1 && text[0] == '.')) {
            if (size + 2 > capacity - *length) {
                return false;
            }
            out[(*length)++] = '/';
            for (uint32_t index = 0; index < size; index++) {
                out[(*length)++] = text[index];
            }
        }
        text = *end != '\0' ? end + 1 : end;
    }
    return true;
}

bool playlist_resolve(const char *folder, const char *line, char *out, uint32_t capacity)
{
    uint32_t length = 0;
    if (capacity < 2) {
        return false;
    }
    bool drive = has_drive(line);
    bool absolute = drive || is_separator(line[0]);
    if (!absolute && !append_parts(out, &length, capacity, folder)) {
        return false;
    }
    if (!append_parts(out, &length, capacity, drive ? line + 2 : line)) {
        return false;
    }
    out[length] = '\0';
    return length > 0;
}
