#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint32_t __attribute__((may_alias)) Word;

static bool word_aligned(const void *a, const void *b)
{
    return (((uintptr_t)a | (uintptr_t)b) & 3u) == 0;
}

void *memset(void *destination, int value, size_t count)
{
    uint8_t *bytes = destination;
    if (word_aligned(bytes, bytes)) {
        uint32_t pattern = (uint8_t)value * 0x01010101u;
        Word *words = (Word *)bytes;
        for (; count >= 4; count -= 4) {
            *words++ = pattern;
        }
        bytes = (uint8_t *)words;
    }
    while (count-- > 0) {
        *bytes++ = (uint8_t)value;
    }
    return destination;
}

void *memcpy(void *destination, const void *source, size_t count)
{
    uint8_t *to = destination;
    const uint8_t *from = source;
    if (word_aligned(to, from)) {
        Word *words_to = (Word *)to;
        const Word *words_from = (const Word *)from;
        for (; count >= 4; count -= 4) {
            *words_to++ = *words_from++;
        }
        to = (uint8_t *)words_to;
        from = (const uint8_t *)words_from;
    }
    while (count-- > 0) {
        *to++ = *from++;
    }
    return destination;
}

int memcmp(const void *first, const void *second, size_t count)
{
    const uint8_t *a = first;
    const uint8_t *b = second;
    for (; count > 0; count--, a++, b++) {
        if (*a != *b) {
            return *a < *b ? -1 : 1;
        }
    }
    return 0;
}

size_t strlen(const char *text)
{
    size_t length = 0;
    while (text[length] != '\0') {
        length++;
    }
    return length;
}

void *memmove(void *destination, const void *source, size_t count)
{
    uint8_t *to = destination;
    const uint8_t *from = source;
    if (to < from) {
        while (count-- > 0) {
            *to++ = *from++;
        }
    } else {
        while (count-- > 0) {
            to[count] = from[count];
        }
    }
    return destination;
}
