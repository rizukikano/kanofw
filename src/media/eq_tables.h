#pragma once

#include <stdint.h>

enum {
    EQ_PRESETS = 5,
    EQ_RATE_COUNT = 6,
    EQ_MAX_BANDS = 3,
    EQ_COEFFICIENT_SHIFT = 28
};

typedef struct EqPreset {
    uint8_t bands;
    int32_t pregain;
    int32_t coefficients[EQ_MAX_BANDS][5];
} EqPreset;

extern const char *const EQ_PRESET_NAMES[EQ_PRESETS];
extern const uint32_t EQ_RATES[EQ_RATE_COUNT];
extern const EqPreset EQ_TABLE[EQ_PRESETS][EQ_RATE_COUNT];
