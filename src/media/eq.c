#include "eq.h"

#include <stddef.h>

enum {
    INTERNAL_BITS = 27
};

static int32_t filter(const int32_t *c, EqHistory *h, int32_t x)
{
    int64_t sum = (int64_t)c[0] * x + (int64_t)c[1] * h->x1 + (int64_t)c[2] * h->x2 -
                  (int64_t)c[3] * h->y1 - (int64_t)c[4] * h->y2;
    int64_t y = sum >> EQ_COEFFICIENT_SHIFT;
    int32_t result = y > INT32_MAX / 4 ? INT32_MAX / 4 : y < -(INT32_MAX / 4) ? -(INT32_MAX / 4)
                                                                              : (int32_t)y;
    h->x2 = h->x1;
    h->x1 = x;
    h->y2 = h->y1;
    h->y1 = result;
    return result;
}

void eq_reset(Eq *eq)
{
    for (int channel = 0; channel < 2; channel++) {
        for (int band = 0; band < EQ_MAX_BANDS; band++) {
            eq->history[channel][band] = (EqHistory){0, 0, 0, 0};
        }
    }
}

void eq_configure(Eq *eq, int preset, uint32_t sample_rate)
{
    eq->preset = NULL;
    eq_reset(eq);
    if (preset <= 0 || preset >= EQ_PRESETS) {
        return;
    }
    for (int index = 0; index < EQ_RATE_COUNT; index++) {
        if (EQ_RATES[index] == sample_rate) {
            eq->preset = &EQ_TABLE[preset][index];
        }
    }
}

static void process_channel(const EqPreset *preset, EqHistory *history, int32_t *samples,
                            int count, int32_t limit, int headroom)
{
    int32_t half = headroom > 0 ? 1 << (headroom - 1) : 0;
    for (int index = 0; index < count; index++) {
        int64_t scaled = (int64_t)samples[index] * preset->pregain;
        int32_t value = (int32_t)(scaled >> (EQ_COEFFICIENT_SHIFT - headroom));
        for (int band = 0; band < preset->bands; band++) {
            value = filter(preset->coefficients[band], &history[band], value);
        }
        value = (int32_t)(((int64_t)value + half) >> headroom);
        samples[index] = value > limit ? limit : value < -limit - 1 ? -limit - 1 : value;
    }
}

void eq_process(Eq *eq, int32_t *left, int32_t *right, int count, int bits)
{
    if (eq->preset == NULL || bits < 8 || bits > 24) {
        return;
    }
    int32_t limit = (int32_t)((1u << (bits - 1)) - 1);
    int headroom = INTERNAL_BITS - bits;
    process_channel(eq->preset, eq->history[0], left, count, limit, headroom);
    process_channel(eq->preset, eq->history[1], right, count, limit, headroom);
}
