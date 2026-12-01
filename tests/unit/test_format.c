#include <string.h>

#include "check.h"
#include "format.h"

static void formats_strings_and_numbers(void)
{
    char out[64];
    text_format(out, sizeof out, "%s \xE2\x80\xA2 %u", "Album", 2023u);
    CHECK(strcmp(out, "Album \xE2\x80\xA2 2023") == 0);
    text_format(out, sizeof out, "%d songs", -3);
    CHECK(strcmp(out, "-3 songs") == 0);
    text_format(out, sizeof out, "%u:%02u", 4u, 7u);
    CHECK(strcmp(out, "4:07") == 0);
    text_format(out, sizeof out, "%u:%02u", 0u, 59u);
    CHECK(strcmp(out, "0:59") == 0);
}

static void truncates_to_the_buffer_and_terminates(void)
{
    char out[6];
    memset(out, 'x', sizeof out);
    text_format(out, sizeof out, "%s", "Midnight Circuit");
    CHECK(strcmp(out, "Midni") == 0);
    text_format(out, sizeof out, "%u", 1234567u);
    CHECK(strcmp(out, "12345") == 0);
}

static void handles_extreme_values(void)
{
    char out[16];
    text_format(out, sizeof out, "%d", (int)0x80000000u);
    CHECK(strcmp(out, "-2147483648") == 0);
    text_format(out, sizeof out, "%u", 0xFFFFFFFFu);
    CHECK(strcmp(out, "4294967295") == 0);
    text_format(out, sizeof out, "100%%");
    CHECK(strcmp(out, "100%") == 0);
}

int main(void)
{
    formats_strings_and_numbers();
    truncates_to_the_buffer_and_terminates();
    handles_extreme_values();
    return check_report();
}
