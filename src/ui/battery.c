#include "battery.h"

#include <stddef.h>

enum {
    ADC_FULL_SCALE_MILLIVOLTS = 5000,
    ADC_STEPS = 1024,
    PERCENT_PER_POINT = 10,
    FULL_PERCENT = 100,
    LOWEST_PLAUSIBLE_MILLIVOLTS = 2800,
    HIGHEST_PLAUSIBLE_MILLIVOLTS = 4500,
    CHARGING_OFFSET_MILLIVOLTS = 50
};

static const uint16_t CURVE_MILLIVOLTS[] = {3450, 3580, 3660, 3710, 3750, 3800,
                                            3850, 3920, 4000, 4100, 4200};

static const uint8_t PERCENT_FOR_LEVEL[BRIGHTNESS_MAX] = {8, 12, 17, 23, 30, 39, 50, 63, 80, 100};

uint32_t battery_millivolts_from_adc(uint16_t raw)
{
    return (uint32_t)raw * ADC_FULL_SCALE_MILLIVOLTS / ADC_STEPS;
}

uint8_t battery_percent_for(uint32_t millivolts)
{
    size_t points = sizeof CURVE_MILLIVOLTS / sizeof CURVE_MILLIVOLTS[0];
    if (millivolts <= CURVE_MILLIVOLTS[0]) {
        return 0;
    }
    for (size_t index = 1; index < points; index++) {
        uint32_t low = CURVE_MILLIVOLTS[index - 1];
        uint32_t high = CURVE_MILLIVOLTS[index];
        if (millivolts <= high) {
            return (uint8_t)((index - 1) * PERCENT_PER_POINT +
                             (millivolts - low) * PERCENT_PER_POINT / (high - low));
        }
    }
    return FULL_PERCENT;
}

bool battery_reading_plausible(uint32_t millivolts)
{
    return millivolts >= LOWEST_PLAUSIBLE_MILLIVOLTS && millivolts <= HIGHEST_PLAUSIBLE_MILLIVOLTS;
}

uint32_t battery_resting_millivolts(uint32_t millivolts, bool charging)
{
    return charging && millivolts > CHARGING_OFFSET_MILLIVOLTS ? millivolts - CHARGING_OFFSET_MILLIVOLTS
                                                               : millivolts;
}

void battery_average_add(BatteryAverage *average, uint32_t millivolts)
{
    average->millivolts[average->next] = (uint16_t)millivolts;
    average->next = (uint8_t)((average->next + 1) % BATTERY_READINGS);
    if (average->count < BATTERY_READINGS) {
        average->count++;
    }
}

uint32_t battery_average_millivolts(const BatteryAverage *average)
{
    if (average->count == 0) {
        return 0;
    }
    uint32_t sum = 0;
    for (int index = 0; index < average->count; index++) {
        sum += average->millivolts[index];
    }
    return sum / average->count;
}

uint32_t brightness_percent(int level)
{
    level = level < BRIGHTNESS_MIN ? BRIGHTNESS_MIN : level > BRIGHTNESS_MAX ? BRIGHTNESS_MAX : level;
    return PERCENT_FOR_LEVEL[level - BRIGHTNESS_MIN];
}

uint32_t brightness_inverted_duty(uint32_t period, uint32_t percent)
{
    return percent >= FULL_PERCENT ? 0 : period - period * percent / FULL_PERCENT;
}
