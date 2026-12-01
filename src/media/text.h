#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum TextEncoding {
    TEXT_LATIN1,
    TEXT_UTF16_BOM,
    TEXT_UTF16_BE,
    TEXT_UTF8,
    TEXT_UTF16_LE
} TextEncoding;

void text_to_utf8(char *out, uint32_t capacity, const uint8_t *in, uint32_t length,
                  TextEncoding encoding);
uint32_t text_terminator_end(const uint8_t *in, uint32_t length, TextEncoding encoding);
int text_leading_number(const char *text);
bool text_key_equals(const uint8_t *key, uint32_t length, const char *expected);
