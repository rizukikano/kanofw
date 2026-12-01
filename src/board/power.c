#include "power.h"

#include "device.h"
#include "gpio.h"
#include "keys.h"
#include "lcd.h"
#include "regs.h"

#define GRF_VBUS_STATUS (GRF_BASE + 0xE8u)
#define GRF_VBUS_PRESENT (1u << 1)

static const Pin CHARGE_STATUS = {2, 3};
static const Pin HEADPHONE_SENSE = {0, 13};

static BatteryAverage average;
static bool charge_pin_ready;
static bool sense_pin_ready;

void power_service(void)
{
    uint16_t raw;
    if (keys_take_battery_raw(&raw)) {
        uint32_t millivolts = battery_millivolts_from_adc(raw);
        if (battery_reading_plausible(millivolts)) {
            battery_average_add(&average, millivolts);
        }
    }
}

bool power_headphones_present(void)
{
    if (!sense_pin_ready) {
        gpio_use_as_gpio(HEADPHONE_SENSE);
        gpio_input(HEADPHONE_SENSE);
        gpio_set_pull(HEADPHONE_SENSE, true);
        sense_pin_ready = true;
    }
    return gpio_read(HEADPHONE_SENSE);
}

BatteryState device_battery(void)
{
    if (!charge_pin_ready) {
        gpio_use_as_gpio(CHARGE_STATUS);
        gpio_input(CHARGE_STATUS);
        charge_pin_ready = true;
    }
    bool usb_power = (REG(GRF_VBUS_STATUS) & GRF_VBUS_PRESENT) != 0;
    uint32_t millivolts = battery_average_millivolts(&average);
    bool charging = usb_power && !gpio_read(CHARGE_STATUS);
    return (BatteryState){
        .known = average.count > 0,
        .usb_power = usb_power,
        .charging = charging,
        .percent = battery_percent_for(battery_resting_millivolts(millivolts, charging)),
        .millivolts = (uint16_t)millivolts,
    };
}

void device_set_brightness(int level)
{
    lcd_set_brightness(brightness_percent(level));
}
