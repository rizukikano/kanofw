#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "eq_tables.h"

typedef struct EqHistory {
    int32_t x1;
    int32_t x2;
    int32_t y1;
    int32_t y2;
    int32_t remainder;
} EqHistory;

typedef struct Eq {
    int bands;
    bool active;
    int32_t pregain;
    int32_t coefficients[EQ_BANDS][5];
    EqHistory history[2][EQ_BANDS];
} Eq;

EqSettings eq_defaults(void);
EqSettings eq_sanitized(EqSettings settings);
const char *eq_builtin_name(int index);
EqSettings eq_builtin(int index);
bool eq_same_curve(const EqSettings *a, const EqSettings *b);
void eq_configure(Eq *eq, const EqSettings *settings, uint32_t sample_rate);
void eq_reset(Eq *eq);
void eq_process(Eq *eq, int32_t *left, int32_t *right, int count, int bits);
