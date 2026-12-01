#include <string.h>

#include "check.h"
#include "power_policy.h"

static BatteryState battery(uint16_t millivolts, bool usb_power)
{
    return (BatteryState){.known = true, .usb_power = usb_power, .millivolts = millivolts};
}

static void choices_cover_off_and_every_listed_duration(void)
{
    CHECK_EQ(power_choice_count(POWER_SCREEN_TIMEOUT), 6);
    CHECK_EQ(power_choice_count(POWER_AUTO_OFF), 5);
    CHECK_EQ(power_choice_count(POWER_SLEEP_TIMER), 6);
    CHECK_EQ(power_choice_ms(POWER_SCREEN_TIMEOUT, 0), 0);
    CHECK_EQ(power_choice_ms(POWER_SCREEN_TIMEOUT, SCREEN_TIMEOUT_DEFAULT), 60000);
    CHECK_EQ(power_choice_ms(POWER_SCREEN_TIMEOUT, 5), 300000);
    CHECK_EQ(power_choice_ms(POWER_AUTO_OFF, AUTO_OFF_DEFAULT), 600000);
    CHECK_EQ(power_choice_ms(POWER_AUTO_OFF, 4), 3600000);
    CHECK_EQ(power_choice_ms(POWER_SLEEP_TIMER, 5), 5400000);
    CHECK_EQ(power_choice_ms(POWER_AUTO_OFF, 5), 0);
    CHECK_EQ(power_choice_ms(POWER_SLEEP_TIMER, -1), 0);
    CHECK_EQ(power_choice_ms(POWER_SLEEP_TIMER, 200), 0);
}

static void durations_read_as_seconds_or_minutes(void)
{
    char text[12];
    power_duration_text(text, sizeof text, 0, "Never");
    CHECK(strcmp(text, "Never") == 0);
    power_duration_text(text, sizeof text, 15000, "Off");
    CHECK(strcmp(text, "15 s") == 0);
    power_duration_text(text, sizeof text, 60000, "Off");
    CHECK(strcmp(text, "1 min") == 0);
    power_duration_text(text, sizeof text, 5400000, "Off");
    CHECK(strcmp(text, "90 min") == 0);
}

static void an_empty_battery_shuts_down_only_after_staying_low(void)
{
    LowBattery state = {0};
    CHECK(!low_battery_update(&state, battery(3449, false), 1000));
    CHECK(!low_battery_update(&state, battery(3449, false), 3999));
    CHECK(low_battery_update(&state, battery(3300, false), 4000));
    CHECK(!low_battery_update(&state, battery(3450, false), 4100));
    CHECK(!low_battery_update(&state, battery(3400, false), 4200));
    CHECK(!low_battery_update(&state, battery(3400, false), 7199));
    CHECK(low_battery_update(&state, battery(3400, false), 7200));
}

static void usb_power_or_an_unknown_reading_never_shuts_down(void)
{
    LowBattery state = {0};
    CHECK(!low_battery_update(&state, battery(3000, true), 0));
    CHECK(!low_battery_update(&state, battery(3000, true), 60000));
    BatteryState unknown = {.known = false, .millivolts = 0};
    CHECK(!low_battery_update(&state, unknown, 60000));
    CHECK(!low_battery_update(&state, unknown, 120000));
    CHECK(!low_battery_update(&state, battery(3000, false), 120000));
    CHECK(!low_battery_update(&state, battery(3000, true), 121000));
    CHECK(!low_battery_update(&state, battery(3000, false), 125000));
    CHECK(low_battery_update(&state, battery(3000, false), 128000));
}

static void the_clock_wrapping_does_not_break_the_hold(void)
{
    LowBattery state = {0};
    CHECK(!low_battery_update(&state, battery(3000, false), 0xFFFFFF00u));
    CHECK(!low_battery_update(&state, battery(3000, false), 0x00000100u));
    CHECK(low_battery_update(&state, battery(3000, false), 0xFFFFFF00u + LOW_BATTERY_HOLD_MS));
}

static void pulling_the_headphones_pauses_and_plugging_back_resumes(void)
{
    OutputWatch watch = {0};
    CHECK_EQ(output_watch_update(&watch, true, false, true, 0), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, false, false, true, 1000), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, false, false, true, 1149), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, false, false, true, 1150), OUTPUT_PAUSE);
    CHECK_EQ(output_watch_update(&watch, false, false, false, 1200), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, false, false, 5000), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, false, false, 6199), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, false, false, 6200), OUTPUT_RESUME);
    CHECK_EQ(output_watch_update(&watch, true, false, true, 6300), OUTPUT_KEEP);
}

static void a_brief_contact_bounce_is_ignored(void)
{
    OutputWatch watch = {0};
    output_watch_update(&watch, true, false, true, 0);
    CHECK_EQ(output_watch_update(&watch, false, false, true, 100), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, false, true, 200), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, false, false, true, 249), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, false, true, 260), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, false, true, 5000), OUTPUT_KEEP);
}

static void nothing_happens_when_music_was_not_playing(void)
{
    OutputWatch watch = {0};
    output_watch_update(&watch, true, false, false, 0);
    output_watch_update(&watch, false, false, false, 10);
    CHECK_EQ(output_watch_update(&watch, false, false, false, 500), OUTPUT_KEEP);
    output_watch_update(&watch, true, false, false, 600);
    CHECK_EQ(output_watch_update(&watch, true, false, false, 3000), OUTPUT_KEEP);
}

static void pressing_play_by_hand_cancels_the_automatic_resume(void)
{
    OutputWatch watch = {0};
    output_watch_update(&watch, true, false, true, 0);
    output_watch_update(&watch, false, false, true, 10);
    CHECK_EQ(output_watch_update(&watch, false, false, true, 200), OUTPUT_PAUSE);
    CHECK_EQ(output_watch_update(&watch, false, false, true, 300), OUTPUT_KEEP);
    output_watch_update(&watch, false, false, false, 400);
    output_watch_update(&watch, true, false, false, 500);
    CHECK_EQ(output_watch_update(&watch, true, false, false, 3000), OUTPUT_KEEP);
}

static void losing_bluetooth_pauses_and_its_return_resumes(void)
{
    OutputWatch watch = {0};
    CHECK_EQ(output_watch_update(&watch, true, true, true, 0), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, false, true, 10), OUTPUT_PAUSE);
    CHECK_EQ(output_watch_update(&watch, true, false, false, 20), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, true, false, 9000), OUTPUT_RESUME);
}

static void connecting_bluetooth_keeps_playing_and_a_plug_does_not_resume_a_bluetooth_pause(void)
{
    OutputWatch watch = {0};
    output_watch_update(&watch, true, false, true, 0);
    CHECK_EQ(output_watch_update(&watch, true, true, true, 100), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, false, true, true, 200), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, false, true, true, 2000), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, false, false, true, 2100), OUTPUT_PAUSE);
    output_watch_update(&watch, true, false, false, 2200);
    CHECK_EQ(output_watch_update(&watch, true, false, false, 9000), OUTPUT_KEEP);
    CHECK_EQ(output_watch_update(&watch, true, true, false, 9100), OUTPUT_RESUME);
}

int main(void)
{
    choices_cover_off_and_every_listed_duration();
    durations_read_as_seconds_or_minutes();
    an_empty_battery_shuts_down_only_after_staying_low();
    usb_power_or_an_unknown_reading_never_shuts_down();
    the_clock_wrapping_does_not_break_the_hold();
    pulling_the_headphones_pauses_and_plugging_back_resumes();
    a_brief_contact_bounce_is_ignored();
    nothing_happens_when_music_was_not_playing();
    pressing_play_by_hand_cancels_the_automatic_resume();
    losing_bluetooth_pauses_and_its_return_resumes();
    connecting_bluetooth_keeps_playing_and_a_plug_does_not_resume_a_bluetooth_pause();
    return check_report();
}
