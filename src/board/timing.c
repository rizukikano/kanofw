#include "timing.h"

#include "regs.h"

#define CRYSTAL_MODE_NO_DIVIDER 0x3F000000u
#define CRYSTAL_MODE_SLOW 0x00010000u
#define CLOCK_SELECT_UNDIVIDED 0xFFFF0000u
#define PCLK_UNDIVIDED 0x03000000u
#define SPEED_CORE_SLOW 0x30400000u
#define SPEED_BUS_SLOW 0xC0000000u
#define SYSTICK_FREE_RUNNING 0x5u
#define SYSTICK_MASK 0xFFFFFFu

enum {
    CRYSTAL_MHZ = 24,
    US_PER_MS = 1000
};

static uint32_t last_counter;
static uint32_t pending_ticks;
static uint32_t elapsed_ms;
static uint32_t ticks_per_us;

static void run_from_crystal(void)
{
    REG(CRU_MODE) = CRYSTAL_MODE_NO_DIVIDER;
    REG(CRU_MODE) = CRYSTAL_MODE_SLOW;
    REG(CRU_CLOCK_SELECT) = CLOCK_SELECT_UNDIVIDED;
    REG(CRU_PCLK_SELECT) = PCLK_UNDIVIDED;
    REG(CRU_MODE) = CRYSTAL_MODE_NO_DIVIDER;
    REG(GRF_CORE_BUS_SPEED) = SPEED_CORE_SLOW;
    REG(GRF_CORE_BUS_SPEED) = SPEED_BUS_SLOW;
}

static uint32_t ticks_since_last_read(void)
{
    uint32_t now = REG(SYSTICK_CURRENT) & SYSTICK_MASK;
    uint32_t elapsed = (last_counter - now) & SYSTICK_MASK;
    last_counter = now;
    return elapsed;
}

void timing_init(void)
{
    run_from_crystal();
    REG(SYSTICK_CTRL) = 0;
    REG(SYSTICK_RELOAD) = SYSTICK_MASK;
    REG(SYSTICK_CURRENT) = 0;
    REG(SYSTICK_CTRL) = SYSTICK_FREE_RUNNING;
    last_counter = REG(SYSTICK_CURRENT) & SYSTICK_MASK;
    ticks_per_us = CRYSTAL_MHZ;
}

uint32_t timing_core_mhz(void)
{
    return ticks_per_us;
}

uint32_t timing_pclk_hz(void)
{
    return ticks_per_us == CRYSTAL_MHZ ? CRYSTAL_MHZ * 1000000u : ticks_per_us * 1000000u / 4;
}

void timing_set_core_mhz(uint32_t mhz)
{
    millis();
    pending_ticks = pending_ticks * mhz / ticks_per_us;
    ticks_per_us = mhz;
}

uint32_t millis(void)
{
    pending_ticks += ticks_since_last_read();
    uint32_t ticks_per_ms = ticks_per_us * US_PER_MS;
    elapsed_ms += pending_ticks / ticks_per_ms;
    pending_ticks %= ticks_per_ms;
    return elapsed_ms;
}

uint32_t micros(void)
{
    uint32_t milliseconds = millis();
    return milliseconds * US_PER_MS + pending_ticks / ticks_per_us;
}

void delay_us(uint32_t microseconds)
{
    uint32_t remaining = microseconds * ticks_per_us;
    pending_ticks += ticks_since_last_read();
    while (remaining > 0) {
        uint32_t elapsed = ticks_since_last_read();
        pending_ticks += elapsed;
        remaining = elapsed >= remaining ? 0 : remaining - elapsed;
    }
}

void delay_ms(uint32_t milliseconds)
{
    while (milliseconds-- > 0) {
        delay_us(1000);
    }
}
