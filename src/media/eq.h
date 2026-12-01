#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "eq_tables.h"

typedef struct EqHistory {
    int32_t x1;
    int32_t x2;
    int32_t y1;
    int32_t y2;
} EqHistory;

typedef struct Eq {
    const EqPreset *preset;
    EqHistory history[2][EQ_MAX_BANDS];
} Eq;

void eq_configure(Eq *eq, int preset, uint32_t sample_rate);
void eq_reset(Eq *eq);
void eq_process(Eq *eq, int32_t *left, int32_t *right, int count, int bits);
