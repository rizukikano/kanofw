#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "battery.h"

enum {
    SCREEN_TIMEOUT_DEFAULT = 3,
    AUTO_OFF_DEFAULT = 2,
    LOW_BATTERY_MILLIVOLTS = 3450,
    LOW_BATTERY_HOLD_MS = 3000,
    JACK_REMOVAL_MS = 150,
    JACK_INSERTION_MS = 1200
};

typedef enum PowerChoice {
    POWER_SCREEN_TIMEOUT,
    POWER_AUTO_OFF,
    POWER_SLEEP_TIMER
} PowerChoice;

typedef struct LowBattery {
    bool below;
    uint32_t since;
} LowBattery;

typedef enum OutputKind {
    OUTPUT_NONE,
    OUTPUT_WIRED,
    OUTPUT_WIRELESS
} OutputKind;

typedef enum OutputAction {
    OUTPUT_KEEP,
    OUTPUT_PAUSE,
    OUTPUT_RESUME
} OutputAction;

typedef struct OutputWatch {
    bool started;
    bool jack;
    bool candidate;
    bool paused;
    uint8_t output;
    uint8_t lost;
    uint32_t since;
} OutputWatch;

int power_choice_count(PowerChoice kind);
uint32_t power_choice_ms(PowerChoice kind, int choice);
void power_duration_text(char *text, int capacity, uint32_t duration_ms, const char *none);
bool low_battery_update(LowBattery *state, BatteryState battery, uint32_t now_ms);
OutputAction output_watch_update(OutputWatch *watch, bool jack_raw, bool wireless, bool playing,
                                 uint32_t now_ms);
