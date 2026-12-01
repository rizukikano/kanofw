#include <stddef.h>
#include <stdint.h>

void *memset(void *destination, int value, size_t count)
{
    uint8_t *bytes = destination;
    while (count-- > 0) {
        *bytes++ = (uint8_t)value;
    }
    return destination;
}

void *memcpy(void *destination, const void *source, size_t count)
{
    uint8_t *to = destination;
    const uint8_t *from = source;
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
