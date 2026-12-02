#include "eq.h"

#include <stddef.h>

enum {
    INTERNAL_BITS = 27
};

static int32_t filter(const int32_t *c, EqHistory *h, int32_t x)
{
    int64_t sum = (int64_t)c[0] * x + (int64_t)c[1] * h->x1 + (int64_t)c[2] * h->x2 -
                  (int64_t)c[3] * h->y1 - (int64_t)c[4] * h->y2;
    sum += h->remainder;
    int64_t y = sum >> EQ_COEFFICIENT_SHIFT;
    h->remainder = (int32_t)(sum & (((int64_t)1 << EQ_COEFFICIENT_SHIFT) - 1));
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
        for (int band = 0; band < EQ_BANDS; band++) {
            eq->history[channel][band] = (EqHistory){0, 0, 0, 0, 0};
        }
    }
}

EqSettings eq_defaults(void)
{
    static const uint8_t FREQUENCIES[EQ_BANDS] = {2, 5, 8, 11, 14, 17, 20, 23, 26, 29};
    EqSettings settings = {.on = false};
    for (int band = 0; band < EQ_BANDS; band++) {
        settings.bands[band] = (EqBand){FREQUENCIES[band], 0, band == 0 || band == EQ_BANDS - 1 ? 1 : 2};
    }
    return settings;
}

static const char *const BUILTIN_NAMES[EQ_BUILTINS] = {"Flat", "Bass boost", "Treble boost",
                                                       "Vocal"};
static const int8_t BUILTIN_GAINS[EQ_BUILTINS][EQ_BANDS] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {6, 5, 3, 1, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 0, 1, 3, 4, 5},
    {-2, -1, 0, 1, 3, 3, 2, 0, -1, -1}};

const char *eq_builtin_name(int index)
{
    return BUILTIN_NAMES[index >= 0 && index < EQ_BUILTINS ? index : 0];
}

EqSettings eq_builtin(int index)
{
    EqSettings settings = eq_defaults();
    for (int band = 0; band < EQ_BANDS && index >= 0 && index < EQ_BUILTINS; band++) {
        settings.bands[band].gain = BUILTIN_GAINS[index][band];
    }
    return settings;
}

bool eq_same_curve(const EqSettings *a, const EqSettings *b)
{
    for (int band = 0; band < EQ_BANDS; band++) {
        if (a->bands[band].frequency != b->bands[band].frequency ||
            a->bands[band].gain != b->bands[band].gain || a->bands[band].q != b->bands[band].q) {
            return false;
        }
    }
    return true;
}

EqSettings eq_sanitized(EqSettings settings)
{
    EqSettings defaults = eq_defaults();
    for (int band = 0; band < EQ_BANDS; band++) {
        EqBand *entry = &settings.bands[band];
        if (entry->frequency >= EQ_FREQUENCY_COUNT || entry->q >= EQ_Q_COUNT ||
            entry->gain < -EQ_MAX_GAIN || entry->gain > EQ_MAX_GAIN) {
            *entry = defaults.bands[band];
        }
    }
    if (settings.preamp > 0 || settings.preamp < -EQ_MAX_PREAMP_CUT) {
        settings.preamp = 0;
    }
    return settings;
}

static int64_t times(int64_t a, int64_t b, int shift)
{
    return (a * b) >> shift;
}

static void design(int32_t *out, int band, EqBand entry, int rate_index)
{
    enum {
        GAIN_SHIFT = 24,
        UNIT_SHIFT = 32
    };
    int64_t one = (int64_t)1 << UNIT_SHIFT;
    int position = rate_index * EQ_FREQUENCY_COUNT + entry.frequency;
    int64_t k = EQ_ONE_MINUS_COSINE[position];
    int64_t alpha = times(EQ_SINE[position], EQ_HALF_INVERSE_Q[entry.q], 30 + GAIN_SHIFT - UNIT_SHIFT);
    int64_t a = EQ_AMPLITUDE[EQ_MAX_GAIN + entry.gain];
    int64_t numerator[3];
    int64_t denominator[3];
    if (band != 0 && band != EQ_BANDS - 1) {
        int64_t boosted = times(alpha, a, GAIN_SHIFT);
        int64_t cut = times(alpha, EQ_AMPLITUDE[EQ_MAX_GAIN - entry.gain], GAIN_SHIFT);
        numerator[0] = one + boosted;
        numerator[1] = 2 * (k - one);
        numerator[2] = one - boosted;
        denominator[0] = one + cut;
        denominator[1] = numerator[1];
        denominator[2] = one - cut;
    } else {
        int64_t root = 2 * times(alpha, EQ_ROOT_AMPLITUDE[EQ_MAX_GAIN + entry.gain], GAIN_SHIFT);
        int64_t wide_a = a << (UNIT_SHIFT - GAIN_SHIFT);
        int64_t plus_k = times(k, a, GAIN_SHIFT) + k;
        int64_t minus_k = times(k, a, GAIN_SHIFT) - k;
        int64_t near_two = 2 * one + minus_k;
        int64_t near_two_a = 2 * wide_a - minus_k;
        int64_t edge = plus_k - 2 * one;
        int64_t edge_a = 2 * wide_a - plus_k;
        bool low = band == 0;
        int64_t top = low ? near_two : near_two_a;
        int64_t bottom = low ? near_two_a : near_two;
        numerator[0] = times(top + root, a, GAIN_SHIFT);
        numerator[1] = 2 * times(low ? edge : -edge_a, a, GAIN_SHIFT);
        numerator[2] = times(top - root, a, GAIN_SHIFT);
        denominator[0] = bottom + root;
        denominator[1] = 2 * (low ? -edge_a : edge);
        denominator[2] = bottom - root;
    }
    int64_t scale = denominator[0] >> 2;
    int64_t lift = (int64_t)1 << (EQ_COEFFICIENT_SHIFT - 2);
    out[0] = (int32_t)(numerator[0] * lift / scale);
    out[1] = (int32_t)(numerator[1] * lift / scale);
    out[2] = (int32_t)(numerator[2] * lift / scale);
    out[3] = (int32_t)(denominator[1] * lift / scale);
    out[4] = (int32_t)(denominator[2] * lift / scale);
}

static int headroom_for(const EqSettings *settings)
{
    int largest = 0;
    int total = 0;
    for (int band = 0; band < EQ_BANDS; band++) {
        int gain = settings->bands[band].gain;
        if (gain > 0) {
            total += gain;
            largest = gain > largest ? gain : largest;
        }
    }
    int headroom = largest + (total - largest + 1) / 2;
    return headroom > EQ_MAX_HEADROOM ? EQ_MAX_HEADROOM : headroom;
}

void eq_configure(Eq *eq, const EqSettings *settings, uint32_t sample_rate)
{
    eq->bands = 0;
    eq->active = false;
    eq_reset(eq);
    int rate_index = -1;
    for (int index = 0; index < EQ_RATE_COUNT; index++) {
        if (EQ_RATES[index] == sample_rate) {
            rate_index = index;
        }
    }
    if (settings == NULL || !settings->on || rate_index < 0) {
        return;
    }
    EqSettings clean = eq_sanitized(*settings);
    for (int band = 0; band < EQ_BANDS; band++) {
        if (clean.bands[band].gain != 0 &&
            EQ_FREQUENCY_HZ[clean.bands[band].frequency] * 2u < sample_rate) {
            design(eq->coefficients[eq->bands++], band, clean.bands[band], rate_index);
        }
    }
    int headroom = headroom_for(&clean);
    headroom = eq->bands > 0 && headroom < EQ_MIN_HEADROOM ? EQ_MIN_HEADROOM : headroom;
    headroom -= clean.preamp;
    eq->pregain = EQ_ATTENUATION[headroom > EQ_MAX_HEADROOM ? EQ_MAX_HEADROOM : headroom];
    eq->active = eq->bands > 0 || clean.preamp < 0;
}

static void process_channel(const Eq *preset, EqHistory *history, int32_t *samples,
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
    if (!eq->active || bits < 8 || bits > 24) {
        return;
    }
    int32_t limit = (int32_t)((1u << (bits - 1)) - 1);
    int headroom = INTERNAL_BITS - bits;
    process_channel(eq, eq->history[0], left, count, limit, headroom);
    process_channel(eq, eq->history[1], right, count, limit, headroom);
}
