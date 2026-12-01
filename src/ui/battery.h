#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    BATTERY_READINGS = 32,
    BRIGHTNESS_MIN = 1,
    BRIGHTNESS_MAX = 10
};

typedef struct BatteryAverage {
    uint16_t millivolts[BATTERY_READINGS];
    uint8_t count;
    uint8_t next;
} BatteryAverage;

typedef struct BatteryState {
    bool known;
    bool charging;
    bool usb_power;
    uint8_t percent;
    uint16_t millivolts;
} BatteryState;

uint32_t battery_millivolts_from_adc(uint16_t raw);
uint8_t battery_percent_for(uint32_t millivolts);
bool battery_reading_plausible(uint32_t millivolts);
uint32_t battery_resting_millivolts(uint32_t millivolts, bool charging);
void battery_average_add(BatteryAverage *average, uint32_t millivolts);
uint32_t battery_average_millivolts(const BatteryAverage *average);
uint32_t brightness_percent(int level);
uint32_t brightness_inverted_duty(uint32_t period, uint32_t percent);
