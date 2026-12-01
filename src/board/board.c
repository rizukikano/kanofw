#include "board.h"

#include "clock.h"
#include "gpio.h"
#include "lcd.h"
#include "regs.h"
#include "timing.h"

#define WATCHDOG_GATE_OPEN 0x80000000u
#define WATCHDOG_RESET_ASSERT 0x80008000u
#define WATCHDOG_RESET_RELEASE 0x80000000u
#define WATCHDOG_DISABLED 0x14u

static const Pin POWER_HOLD = {2, 6};

static void stop_watchdog(void)
{
    REG(CRU_WATCHDOG_GATE) = WATCHDOG_GATE_OPEN;
    REG(CRU_WATCHDOG_RESET) = WATCHDOG_RESET_ASSERT;
    delay_ms(1);
    REG(CRU_WATCHDOG_RESET) = WATCHDOG_RESET_RELEASE;
    REG(WDT_CONTROL) = WATCHDOG_DISABLED;
}

static void hold_power_and_rails(void)
{
    gpio_output(POWER_HOLD, true);
    gpio_output((Pin){2, 8}, true);
    gpio_output((Pin){2, 0}, true);
    gpio_output((Pin){0, 14}, true);
}

void board_init(void)
{
    timing_init();
    stop_watchdog();
    hold_power_and_rails();
    clock_run_fast();
    lcd_init();
}

void board_power_off(void)
{
    lcd_backlight(false);
    __asm__ volatile("cpsid i" ::: "memory");
    gpio_output(POWER_HOLD, false);
    for (;;) {
    }
}
