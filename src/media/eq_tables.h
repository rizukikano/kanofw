#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    EQ_BANDS = 10,
    EQ_MIN_HEADROOM = 3,
    EQ_MAX_PREAMP_CUT = 12,
    EQ_BUILTINS = 4,
    EQ_RATE_COUNT = 6,
    EQ_FREQUENCY_COUNT = 31,
    EQ_Q_COUNT = 7,
    EQ_MAX_GAIN = 12,
    EQ_MAX_HEADROOM = 36,
    EQ_COEFFICIENT_SHIFT = 28
};

typedef struct EqBand {
    uint8_t frequency;
    int8_t gain;
    uint8_t q;
} EqBand;

typedef struct EqSettings {
    bool on;
    int8_t preamp;
    EqBand bands[EQ_BANDS];
} EqSettings;

extern const uint32_t EQ_RATES[EQ_RATE_COUNT];
extern const uint16_t EQ_FREQUENCY_HZ[EQ_FREQUENCY_COUNT];
extern const uint8_t EQ_Q_TENTHS[EQ_Q_COUNT];
extern const int32_t EQ_SINE[EQ_RATE_COUNT * EQ_FREQUENCY_COUNT];
extern const int64_t EQ_ONE_MINUS_COSINE[EQ_RATE_COUNT * EQ_FREQUENCY_COUNT];
extern const int32_t EQ_AMPLITUDE[2 * EQ_MAX_GAIN + 1];
extern const int32_t EQ_ROOT_AMPLITUDE[2 * EQ_MAX_GAIN + 1];
extern const int32_t EQ_HALF_INVERSE_Q[EQ_Q_COUNT];
extern const int32_t EQ_ATTENUATION[EQ_MAX_HEADROOM + 1];
