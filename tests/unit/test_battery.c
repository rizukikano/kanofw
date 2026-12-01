#include "battery.h"
#include "check.h"

static void adc_readings_convert_to_millivolts_on_a_5_volt_scale(void)
{
    CHECK_EQ(battery_millivolts_from_adc(0), 0);
    CHECK_EQ(battery_millivolts_from_adc(1023), 4995);
    CHECK_EQ(battery_millivolts_from_adc(819), 3999);
}

static void percent_follows_the_discharge_curve_and_is_clamped(void)
{
    CHECK_EQ(battery_percent_for(3000), 0);
    CHECK_EQ(battery_percent_for(3450), 0);
    CHECK_EQ(battery_percent_for(3800), 50);
    CHECK_EQ(battery_percent_for(3775), 45);
    CHECK_EQ(battery_percent_for(4200), 100);
    CHECK_EQ(battery_percent_for(4400), 100);
    uint8_t previous = 0;
    for (uint32_t millivolts = 3400; millivolts <= 4300; millivolts += 5) {
        uint8_t percent = battery_percent_for(millivolts);
        CHECK(percent >= previous);
        previous = percent;
    }
}

static void the_average_uses_only_the_latest_readings(void)
{
    BatteryAverage average = {0};
    CHECK_EQ(battery_average_millivolts(&average), 0);
    battery_average_add(&average, 3000);
    battery_average_add(&average, 4000);
    CHECK_EQ(battery_average_millivolts(&average), 3500);
    for (int index = 0; index < BATTERY_READINGS; index++) {
        battery_average_add(&average, 3900);
    }
    CHECK_EQ(battery_average_millivolts(&average), 3900);
}

static void brightness_levels_map_to_rising_duty_and_full_means_steady_on(void)
{
    CHECK_EQ(brightness_percent(0), 8);
    CHECK_EQ(brightness_percent(10), 100);
    CHECK_EQ(brightness_percent(99), 100);
    CHECK_EQ(brightness_inverted_duty(5000, 100), 0);
    CHECK_EQ(brightness_inverted_duty(5000, 8), 4600);
    CHECK_EQ(brightness_inverted_duty(5000, 50), 2500);
    for (int level = BRIGHTNESS_MIN; level < BRIGHTNESS_MAX; level++) {
        CHECK(brightness_percent(level) < brightness_percent(level + 1));
    }
}

static void impossible_readings_are_rejected_and_charging_lowers_the_estimate(void)
{
    CHECK(!battery_reading_plausible(0));
    CHECK(!battery_reading_plausible(4995));
    CHECK(!battery_reading_plausible(2799));
    CHECK(battery_reading_plausible(3700));
    CHECK(battery_reading_plausible(4200));
    CHECK_EQ(battery_resting_millivolts(4150, true), 4100);
    CHECK_EQ(battery_resting_millivolts(4150, false), 4150);
    CHECK(battery_percent_for(battery_resting_millivolts(4150, true)) < battery_percent_for(4150));
}

int main(void)
{
    adc_readings_convert_to_millivolts_on_a_5_volt_scale();
    percent_follows_the_discharge_curve_and_is_clamped();
    the_average_uses_only_the_latest_readings();
    impossible_readings_are_rejected_and_charging_lowers_the_estimate();
    brightness_levels_map_to_rising_duty_and_full_means_steady_on();
    return check_report();
}
