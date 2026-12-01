#pragma once

#include <stdio.h>

static int check_failures;
static int check_count;

#define CHECK(condition)                                                                   \
    do {                                                                                   \
        check_count++;                                                                     \
        if (!(condition)) {                                                                \
            check_failures++;                                                              \
            fprintf(stderr, "%s:%d: %s: CHECK(%s) failed\n", __FILE__, __LINE__, __func__, \
                    #condition);                                                           \
        }                                                                                  \
    } while (0)

#define CHECK_EQ(actual, expected)                                                       \
    do {                                                                                 \
        long check_actual = (long)(actual);                                              \
        long check_expected = (long)(expected);                                          \
        check_count++;                                                                   \
        if (check_actual != check_expected) {                                            \
            check_failures++;                                                            \
            fprintf(stderr, "%s:%d: %s: %s == %ld, expected %ld\n", __FILE__, __LINE__, \
                    __func__, #actual, check_actual, check_expected);                    \
        }                                                                                \
    } while (0)

static int check_report(void)
{
    printf("%d checks, %d failed\n", check_count, check_failures);
    return check_failures == 0 ? 0 : 1;
}
