#include "clock.h"

#include "regs.h"
#include "timing.h"

#define PLL_CON0 (CRU_BASE + 0x00u)
#define PLL_CON1 (CRU_BASE + 0x04u)
#define PLL_CON2 (CRU_BASE + 0x08u)

#define CON0_WRITE_ENABLE 0xFFFF0000u
#define CON1_WRITE_ENABLE 0x11FF0000u
#define CON1_INTEGER_MODE (1u << 12)
#define CON1_PREPARE 0x80008000u
#define CON1_POWER_DOWN 0x40004000u
#define CON1_POWER_UP 0x40000000u
#define CON1_LOCKED (1u << 10)
#define CON2_BEFORE_POWER_UP 0x08000000u
#define CON2_KEPT_BITS 0x0F000000u
#define CON2_POWER_DOWN_BITS 0x0D000000u
#define CLOCK_SELECT_UNDIVIDED 0xFFFF0000u
#define PCLK_SELECT_WRITE_ENABLE 0x03000000u
#define MODE_FROM_PLL 0x00010001u
#define SPEED_CORE_FAST 0x30403040u
#define SPEED_CORE_SLOW 0x30400000u
#define SPEED_BUS_SLOW 0xC0000000u

enum {
    FAST_MHZ = 200,
    REFERENCE_DIVIDER = 6,
    FEEDBACK_DIVIDER = 100,
    POST_DIVIDER_1 = 1,
    POST_DIVIDER_2 = 2,
    PCLK_SHIFT = 2,
    LOCK_TIMEOUT_MS = 200,
    SETTLE_US = 10
};

static void power_down_pll(void)
{
    REG(PLL_CON2) = REG(PLL_CON2) | CON2_POWER_DOWN_BITS;
    REG(PLL_CON1) = CON1_POWER_DOWN;
    REG(GRF_CORE_BUS_SPEED) = SPEED_CORE_SLOW;
    REG(GRF_CORE_BUS_SPEED) = SPEED_BUS_SLOW;
}

static void program_pll(void)
{
    REG(PLL_CON1) = CON1_PREPARE;
    REG(PLL_CON1) = CON1_POWER_DOWN;
    REG(PLL_CON2) = CON2_BEFORE_POWER_UP;
    REG(PLL_CON0) = CON0_WRITE_ENABLE | POST_DIVIDER_1 << 12 | FEEDBACK_DIVIDER;
    REG(PLL_CON1) = CON1_WRITE_ENABLE | CON1_INTEGER_MODE | POST_DIVIDER_2 << 6 | REFERENCE_DIVIDER;
    REG(PLL_CON2) = REG(PLL_CON2) & CON2_KEPT_BITS;
    REG(PLL_CON1) = CON1_POWER_UP;
    REG(GRF_CORE_BUS_SPEED) = SPEED_CORE_FAST;
    REG(GRF_CORE_BUS_SPEED) = SPEED_BUS_SLOW;
}

static bool wait_for_lock(void)
{
    uint32_t start = millis();
    while ((REG(PLL_CON1) & CON1_LOCKED) == 0) {
        if (millis() - start >= LOCK_TIMEOUT_MS) {
            return false;
        }
    }
    return true;
}

bool clock_run_fast(void)
{
    program_pll();
    if (!wait_for_lock()) {
        power_down_pll();
        return false;
    }
    REG(CRU_CLOCK_SELECT) = CLOCK_SELECT_UNDIVIDED;
    delay_us(SETTLE_US);
    REG(CRU_PCLK_SELECT) = PCLK_SELECT_WRITE_ENABLE | PCLK_SHIFT << 8;
    delay_us(SETTLE_US);
    REG(CRU_MODE) = MODE_FROM_PLL;
    timing_set_core_mhz(FAST_MHZ);
    return true;
}
