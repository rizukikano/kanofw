#include "format.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct Output {
    char *out;
    size_t size;
    size_t length;
} Output;

static void put(Output *output, char c)
{
    if (output->length + 1 < output->size) {
        output->out[output->length] = c;
    }
    output->length++;
}

static void put_number(Output *output, uint32_t value, bool negative, int width)
{
    char digits[11];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0);
    if (negative) {
        put(output, '-');
    }
    for (int pad = count; pad < width; pad++) {
        put(output, '0');
    }
    while (count > 0) {
        put(output, digits[--count]);
    }
}

static const char *put_directive(Output *output, const char *format, va_list *arguments)
{
    int width = 0;
    while (*format >= '0' && *format <= '9') {
        width = width * 10 + (*format++ - '0');
    }
    if (*format == 's') {
        for (const char *text = va_arg(*arguments, const char *); *text != '\0'; text++) {
            put(output, *text);
        }
    } else if (*format == 'd') {
        int value = va_arg(*arguments, int);
        uint32_t magnitude = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
        put_number(output, magnitude, value < 0, width);
    } else if (*format == 'u') {
        put_number(output, va_arg(*arguments, unsigned), false, width);
    } else {
        put(output, *format);
    }
    return *format != '\0' ? format + 1 : format;
}

void text_format(char *out, size_t size, const char *format, ...)
{
    Output output = {out, size, 0};
    va_list arguments;
    va_start(arguments, format);
    while (*format != '\0') {
        if (*format == '%') {
            format = put_directive(&output, format + 1, &arguments);
        } else {
            put(&output, *format++);
        }
    }
    va_end(arguments);
    if (size > 0) {
        out[output.length < size ? output.length : size - 1] = '\0';
    }
}
