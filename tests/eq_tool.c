#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/media/eq.h"

enum {
    SAMPLES = 1 << 17
};

static const double PI = 3.14159265358979323846;

static int32_t left[SAMPLES];
static int32_t right[SAMPLES];
static int32_t original[SAMPLES];

int main(int argc, char **argv)
{
    if (argc != 8 + 3 * EQ_BANDS) {
        return 64;
    }
    EqSettings settings = {.on = atoi(argv[1]) != 0, .preamp = (int8_t)atoi(argv[7 + 3 * EQ_BANDS])};
    for (int band = 0; band < EQ_BANDS; band++) {
        settings.bands[band] = (EqBand){(uint8_t)atoi(argv[7 + band * 3]), (int8_t)atoi(argv[8 + band * 3]),
                                        (uint8_t)atoi(argv[9 + band * 3])};
    }
    uint32_t rate = (uint32_t)strtoul(argv[2], NULL, 10);
    int bits = atoi(argv[3]);
    double frequency = atof(argv[4]);
    double amplitude = atof(argv[5]);
    int chunk = atoi(argv[6]);
    double peak = (double)((1 << (bits - 1)) - 1);
    for (int index = 0; index < SAMPLES; index++) {
        double value = amplitude * peak * sin(2 * PI * frequency * index / rate);
        original[index] = (int32_t)lrint(value);
        left[index] = original[index];
        right[index] = original[index];
    }
    static Eq eq;
    eq_configure(&eq, &settings, rate);
    for (int start = 0; start < SAMPLES; start += chunk) {
        int count = SAMPLES - start < chunk ? SAMPLES - start : chunk;
        eq_process(&eq, left + start, right + start, count, bits);
    }
    double in_power = 0;
    double out_power = 0;
    int32_t extreme = 0;
    int mirrored = 1;
    for (int index = SAMPLES / 2; index < SAMPLES; index++) {
        in_power += (double)original[index] * original[index];
        out_power += (double)left[index] * left[index];
        int32_t magnitude = abs(left[index]);
        extreme = magnitude > extreme ? magnitude : extreme;
        if (right[index] != left[index]) {
            mirrored = 0;
        }
    }
    int identical = 1;
    for (int index = 0; index < SAMPLES; index++) {
        identical &= left[index] == original[index];
    }
    printf("%.4f %d %d %d\n", 10 * log10(out_power / in_power), extreme, mirrored, identical);
    uint64_t hash = 1469598103934665603ull;
    for (int index = 0; index < SAMPLES; index++) {
        hash = (hash ^ (uint32_t)left[index]) * 1099511628211ull;
    }
    printf("%llu\n", (unsigned long long)hash);
    return 0;
}
