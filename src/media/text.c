#include <stdbool.h>

#include "text.h"

typedef struct Writer {
    char *out;
    uint32_t capacity;
    uint32_t length;
    bool full;
} Writer;

static void put_codepoint(Writer *writer, uint32_t codepoint)
{
    uint8_t bytes[4];
    uint32_t count;
    if (codepoint < 0x80) {
        bytes[0] = (uint8_t)codepoint;
        count = 1;
    } else if (codepoint < 0x800) {
        bytes[0] = (uint8_t)(0xC0 | codepoint >> 6);
        bytes[1] = (uint8_t)(0x80 | (codepoint & 0x3F));
        count = 2;
    } else if (codepoint < 0x10000) {
        bytes[0] = (uint8_t)(0xE0 | codepoint >> 12);
        bytes[1] = (uint8_t)(0x80 | (codepoint >> 6 & 0x3F));
        bytes[2] = (uint8_t)(0x80 | (codepoint & 0x3F));
        count = 3;
    } else {
        bytes[0] = (uint8_t)(0xF0 | codepoint >> 18);
        bytes[1] = (uint8_t)(0x80 | (codepoint >> 12 & 0x3F));
        bytes[2] = (uint8_t)(0x80 | (codepoint >> 6 & 0x3F));
        bytes[3] = (uint8_t)(0x80 | (codepoint & 0x3F));
        count = 4;
    }
    if (writer->full || writer->length + count >= writer->capacity) {
        writer->full = true;
        return;
    }
    for (uint32_t index = 0; index < count; index++) {
        writer->out[writer->length++] = (char)bytes[index];
    }
}

static uint32_t utf8_sequence(const uint8_t *in, uint32_t length, uint32_t *codepoint)
{
    uint8_t lead = in[0];
    uint32_t count = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3
                                     : (lead & 0xF8) == 0xF0 ? 4 : 0;
    if (count == 0 || count > length) {
        *codepoint = 0xFFFD;
        return 1;
    }
    uint32_t value = count == 1 ? lead : lead & (0x7Fu >> count);
    for (uint32_t index = 1; index < count; index++) {
        if ((in[index] & 0xC0) != 0x80) {
            *codepoint = 0xFFFD;
            return 1;
        }
        value = value << 6 | (in[index] & 0x3F);
    }
    *codepoint = value;
    return count;
}

static void copy_utf8(Writer *writer, const uint8_t *in, uint32_t length)
{
    uint32_t index = 0;
    while (index < length && in[index] != 0) {
        uint32_t codepoint;
        index += utf8_sequence(in + index, length - index, &codepoint);
        put_codepoint(writer, codepoint);
    }
}

static uint16_t unit_at(const uint8_t *in, bool big_endian)
{
    return big_endian ? (uint16_t)(in[0] << 8 | in[1]) : (uint16_t)(in[1] << 8 | in[0]);
}

static void copy_utf16(Writer *writer, const uint8_t *in, uint32_t length, bool big_endian)
{
    for (uint32_t index = 0; index + 1 < length; index += 2) {
        uint32_t unit = unit_at(in + index, big_endian);
        if (unit == 0) {
            return;
        }
        if (unit >= 0xD800 && unit < 0xDC00 && index + 3 < length) {
            uint32_t low = unit_at(in + index + 2, big_endian);
            if (low >= 0xDC00 && low < 0xE000) {
                unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
                index += 2;
            }
        }
        put_codepoint(writer, unit >= 0xD800 && unit < 0xE000 ? 0xFFFD : unit);
    }
}

void text_to_utf8(char *out, uint32_t capacity, const uint8_t *in, uint32_t length,
                  TextEncoding encoding)
{
    Writer writer = {out, capacity, 0, false};
    if (capacity == 0) {
        return;
    }
    if (encoding == TEXT_UTF8) {
        copy_utf8(&writer, in, length);
    } else if (encoding == TEXT_LATIN1) {
        for (uint32_t index = 0; index < length && in[index] != 0; index++) {
            put_codepoint(&writer, in[index]);
        }
    } else if (encoding == TEXT_UTF16_BOM && length >= 2) {
        bool big_endian = in[0] == 0xFE && in[1] == 0xFF;
        bool has_bom = big_endian || (in[0] == 0xFF && in[1] == 0xFE);
        copy_utf16(&writer, in + (has_bom ? 2 : 0), length - (has_bom ? 2 : 0), big_endian);
    } else if (encoding == TEXT_UTF16_BE || encoding == TEXT_UTF16_LE) {
        copy_utf16(&writer, in, length, encoding == TEXT_UTF16_BE);
    }
    while (writer.length > 0 && out[writer.length - 1] == ' ') {
        writer.length--;
    }
    out[writer.length] = '\0';
}

uint32_t text_terminator_end(const uint8_t *in, uint32_t length, TextEncoding encoding)
{
    bool wide = encoding == TEXT_UTF16_BOM || encoding == TEXT_UTF16_BE ||
                encoding == TEXT_UTF16_LE;
    uint32_t step = wide ? 2 : 1;
    for (uint32_t index = 0; index + step <= length; index += step) {
        if (in[index] == 0 && (!wide || in[index + 1] == 0)) {
            return index + step;
        }
    }
    return length;
}

int text_leading_number(const char *text)
{
    while (*text == ' ' || *text == '(') {
        text++;
    }
    int value = 0;
    int digits = 0;
    while (*text >= '0' && *text <= '9' && digits < 9) {
        value = value * 10 + (*text++ - '0');
        digits++;
    }
    return digits > 0 ? value : -1;
}

bool text_key_equals(const uint8_t *key, uint32_t length, const char *expected)
{
    uint32_t index = 0;
    for (; index < length && expected[index] != '\0'; index++) {
        uint8_t c = key[index];
        c = c >= 'a' && c <= 'z' ? (uint8_t)(c - 32) : c;
        if (c != (uint8_t)expected[index]) {
            return false;
        }
    }
    return index == length && expected[index] == '\0';
}
