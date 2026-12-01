#include "extra_ram.h"

#include "regs.h"
#include "timing.h"

#define PMU_POWER 0x5002000Cu
#define PMU_STATUS 0x50020010u
#define PMU_CORE1_DOMAIN 0x2u
#define CORE1_HELD_IN_RESET 0x00040004u
#define CORE1_CLOCK_FIELDS 0xF7000000u
#define BUS_SPEED_SLOW 0xC0000000u

enum {
    CORE1_DIVIDER = 2,
    CORE1_DIVIDER_SHIFT = 12,
    STEP_DELAY_MS = 5,
    POWER_TIMEOUT_MS = 1000,
    TEST_STRIDE = 1021
};

typedef struct Write {
    uint32_t address;
    uint32_t value;
} Write;

static const Write POWER_UP[] = {
    {CRU_BASE + 0xA4u, 0x00040000u},
    {CRU_BASE + 0x90u, 0x170F0000u},
    {CRU_BASE + 0x8Cu, 0x01FF0000u},
    {CRU_BASE + 0xCCu, CORE1_HELD_IN_RESET},
    {GRF_CORE_BUS_SPEED, BUS_SPEED_SLOW},
    {CRU_CLOCK_SELECT, CORE1_CLOCK_FIELDS | (CORE1_DIVIDER - 1u) << CORE1_DIVIDER_SHIFT},
    {CRU_BASE + 0x80u, 0x00040000u},
    {CRU_BASE + 0xC4u, 0x40000000u},
    {CRU_BASE + 0xCCu, 0x00400000u},
    {CRU_BASE + 0xC8u, 0x00070000u},
};

static bool enabled;

static bool wait_for_power(void)
{
    uint32_t start = millis();
    while ((REG(PMU_STATUS) & PMU_CORE1_DOMAIN) != 0) {
        if (millis() - start >= POWER_TIMEOUT_MS) {
            return false;
        }
    }
    return true;
}

bool extra_ram_enable(void)
{
    if (enabled) {
        return true;
    }
    REG(PMU_POWER) = REG(PMU_POWER) & ~PMU_CORE1_DOMAIN;
    if (!wait_for_power()) {
        return false;
    }
    for (uint32_t index = 0; index < sizeof POWER_UP / sizeof POWER_UP[0]; index++) {
        REG(POWER_UP[index].address) = POWER_UP[index].value;
        delay_ms(STEP_DELAY_MS);
    }
    enabled = true;
    return true;
}

static uint32_t pattern(uint32_t offset, uint32_t pass)
{
    return (offset * 2654435761u) ^ (pass != 0 ? 0xFFFFFFFFu : 0x5A5A5A5Au);
}

ExtraRamTest extra_ram_test(void)
{
    ExtraRamTest result = {extra_ram_enable(), false, 0};
    if (!result.powered) {
        return result;
    }
    volatile uint32_t *words = (volatile uint32_t *)(uintptr_t)EXTRA_RAM_BASE;
    uint32_t count = EXTRA_RAM_BYTES / 4;
    for (uint32_t pass = 0; pass < 2; pass++) {
        for (uint32_t index = 0; index < count; index += TEST_STRIDE) {
            words[index] = pattern(index, pass);
        }
        words[count - 1] = pattern(count - 1, pass);
        for (uint32_t index = 0; index < count; index += TEST_STRIDE) {
            if (words[index] != pattern(index, pass)) {
                result.failed_at = EXTRA_RAM_BASE + index * 4;
                return result;
            }
        }
        if (words[count - 1] != pattern(count - 1, pass)) {
            result.failed_at = EXTRA_RAM_BASE + (count - 1) * 4;
            return result;
        }
    }
    result.works = true;
    return result;
}
