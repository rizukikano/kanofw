#include "power.h"

#include "device.h"
#include "gpio.h"
#include "keys.h"
#include "lcd.h"
#include "regs.h"

#define GRF_VBUS_STATUS (GRF_BASE + 0xE8u)
#define GRF_VBUS_PRESENT (1u << 1)

static const Pin CHARGE_STATUS = {2, 3};

static BatteryAverage average;
static bool charge_pin_ready;

void power_service(void)
{
    uint16_t raw;
    if (keys_take_battery_raw(&raw)) {
        battery_average_add(&average, battery_millivolts_from_adc(raw));
    }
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
    return (BatteryState){
        .known = average.count > 0,
        .usb_power = usb_power,
        .charging = usb_power && !gpio_read(CHARGE_STATUS),
        .percent = battery_percent_for(millivolts),
        .millivolts = (uint16_t)millivolts,
    };
}

void device_set_brightness(int level)
{
    lcd_set_brightness(brightness_percent(level));
}
