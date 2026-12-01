#include "power_policy.h"

#include "format.h"

enum {
    MAX_CHOICES = 6,
    MS_PER_SECOND = 1000,
    SECONDS_PER_MINUTE = 60
};

static const uint16_t SECONDS[3][MAX_CHOICES] = {
    {0, 15, 30, 60, 120, 300},
    {0, 300, 600, 1800, 3600, 0},
    {0, 900, 1800, 2700, 3600, 5400},
};

static const uint8_t COUNTS[3] = {6, 5, 6};

int power_choice_count(PowerChoice kind)
{
    return COUNTS[kind];
}

uint32_t power_choice_ms(PowerChoice kind, int choice)
{
    if (choice < 0 || choice >= COUNTS[kind]) {
        return 0;
    }
    return (uint32_t)SECONDS[kind][choice] * MS_PER_SECOND;
}

void power_duration_text(char *text, int capacity, uint32_t duration_ms, const char *none)
{
    uint32_t seconds = duration_ms / MS_PER_SECOND;
    if (seconds == 0) {
        text_format(text, (size_t)capacity, "%s", none);
    } else if (seconds < SECONDS_PER_MINUTE) {
        text_format(text, (size_t)capacity, "%u s", (unsigned)seconds);
    } else {
        text_format(text, (size_t)capacity, "%u min", (unsigned)(seconds / SECONDS_PER_MINUTE));
    }
}

bool low_battery_update(LowBattery *state, BatteryState battery, uint32_t now_ms)
{
    bool below = battery.known && !battery.usb_power &&
                 battery.millivolts < LOW_BATTERY_MILLIVOLTS;
    if (!below) {
        state->below = false;
        return false;
    }
    if (!state->below) {
        state->below = true;
        state->since = now_ms;
    }
    return now_ms - state->since >= LOW_BATTERY_HOLD_MS;
}

static void settle_jack(OutputWatch *watch, bool jack_raw, uint32_t now_ms)
{
    if (jack_raw == watch->jack || jack_raw != watch->candidate) {
        watch->candidate = jack_raw;
        watch->since = now_ms;
    } else if (now_ms - watch->since >= (jack_raw ? JACK_INSERTION_MS : JACK_REMOVAL_MS)) {
        watch->jack = jack_raw;
    }
}

static uint8_t output_kind(bool jack, bool wireless)
{
    return wireless ? OUTPUT_WIRELESS : jack ? OUTPUT_WIRED : OUTPUT_NONE;
}

OutputAction output_watch_update(OutputWatch *watch, bool jack_raw, bool wireless, bool playing,
                                 uint32_t now_ms)
{
    if (!watch->started) {
        *watch = (OutputWatch){.started = true, .jack = jack_raw, .candidate = jack_raw,
                               .output = output_kind(jack_raw, wireless), .since = now_ms};
        return OUTPUT_KEEP;
    }
    settle_jack(watch, jack_raw, now_ms);
    uint8_t output = output_kind(watch->jack, wireless);
    uint8_t previous = watch->output;
    watch->output = output;
    if (playing) {
        watch->paused = false;
    }
    if (output == previous) {
        return OUTPUT_KEEP;
    }
    bool lost = previous == OUTPUT_WIRELESS || (previous == OUTPUT_WIRED && output == OUTPUT_NONE);
    if (lost && playing) {
        watch->paused = true;
        watch->lost = previous;
        return OUTPUT_PAUSE;
    }
    if (watch->paused && output == watch->lost) {
        watch->paused = false;
        return OUTPUT_RESUME;
    }
    return OUTPUT_KEEP;
}
