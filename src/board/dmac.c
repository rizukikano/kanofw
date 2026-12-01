#include "dmac.h"

#include "regs.h"
#include "timing.h"

#define DMAC_BASE 0x60000000u
#define CHANNEL_BASE (DMAC_BASE + 0x58u * 5u)
#define CHANNEL_SAR (CHANNEL_BASE + 0x00u)
#define CHANNEL_DAR (CHANNEL_BASE + 0x08u)
#define CHANNEL_LLP (CHANNEL_BASE + 0x10u)
#define CHANNEL_CTL_LOW (CHANNEL_BASE + 0x18u)
#define CHANNEL_CTL_HIGH (CHANNEL_BASE + 0x1Cu)
#define CHANNEL_CFG_LOW (CHANNEL_BASE + 0x40u)
#define CHANNEL_CFG_HIGH (CHANNEL_BASE + 0x44u)
#define DMAC_MASK_TFR (DMAC_BASE + 0x310u)
#define DMAC_MASK_BLOCK (DMAC_BASE + 0x318u)
#define DMAC_MASK_ERR (DMAC_BASE + 0x330u)
#define DMAC_CLEAR_TFR (DMAC_BASE + 0x338u)
#define DMAC_CLEAR_BLOCK (DMAC_BASE + 0x340u)
#define DMAC_CLEAR_ERR (DMAC_BASE + 0x358u)
#define DMAC_CONFIG (DMAC_BASE + 0x398u)
#define DMAC_CHANNEL_ENABLE (DMAC_BASE + 0x3A0u)
#define DMAC_COMP_TYPE (DMAC_BASE + 0x3F8u)

#define DW_AHB_DMAC_TYPE 0x44571110u
#define CHANNEL_BIT 0x20u
#define CHANNEL_WRITE_ENABLE 0x2000u
#define CFG_LOW_I2S_TX 0x00000840u
#define CFG_HIGH_I2S_TX 0x00001007u
#define CFG_SUSPEND 0x100u
#define CFG_FIFO_EMPTY 0x200u

enum {
    SUSPEND_POLLS = 800,
    STOP_TIMEOUT_MS = 10
};

static bool active;

bool dmac_present(void)
{
    return REG(DMAC_COMP_TYPE) == DW_AHB_DMAC_TYPE;
}

bool dmac_start_ring(const DmaItem *items, uint32_t count)
{
    if (count < 2 || (REG(DMAC_CHANNEL_ENABLE) & CHANNEL_BIT) != 0) {
        return false;
    }
    REG(DMAC_CLEAR_TFR) = CHANNEL_BIT;
    REG(DMAC_CLEAR_BLOCK) = CHANNEL_BIT;
    REG(DMAC_CLEAR_ERR) = CHANNEL_BIT;
    REG(DMAC_MASK_TFR) = CHANNEL_WRITE_ENABLE;
    REG(DMAC_MASK_BLOCK) = CHANNEL_WRITE_ENABLE;
    REG(DMAC_MASK_ERR) = CHANNEL_WRITE_ENABLE;
    REG(CHANNEL_SAR) = items[0].source;
    REG(CHANNEL_DAR) = items[0].destination;
    REG(CHANNEL_LLP) = (uint32_t)(uintptr_t)&items[1];
    REG(CHANNEL_CTL_LOW) = items[0].control_low;
    REG(CHANNEL_CTL_HIGH) = items[0].control_high;
    REG(CHANNEL_CFG_LOW) = CFG_LOW_I2S_TX;
    REG(CHANNEL_CFG_HIGH) = CFG_HIGH_I2S_TX;
    REG(DMAC_CONFIG) = 1;
    REG(DMAC_CHANNEL_ENABLE) = CHANNEL_WRITE_ENABLE | CHANNEL_BIT;
    active = true;
    return true;
}

static void suspend_channel(void)
{
    REG(CHANNEL_CFG_LOW) = REG(CHANNEL_CFG_LOW) | CFG_SUSPEND;
    for (int poll = 0; poll < SUSPEND_POLLS; poll++) {
        if ((REG(CHANNEL_CFG_LOW) & CFG_FIFO_EMPTY) != 0) {
            return;
        }
    }
}

void dmac_stop(void)
{
    if (!active) {
        return;
    }
    if ((REG(DMAC_CHANNEL_ENABLE) & CHANNEL_BIT) != 0) {
        suspend_channel();
        REG(DMAC_CHANNEL_ENABLE) = CHANNEL_WRITE_ENABLE;
        uint32_t start = millis();
        while ((REG(DMAC_CHANNEL_ENABLE) & CHANNEL_BIT) != 0 && millis() - start < STOP_TIMEOUT_MS) {
        }
    }
    REG(CHANNEL_CFG_LOW) = REG(CHANNEL_CFG_LOW) & ~CFG_SUSPEND;
    active = false;
}

uint32_t dmac_source(void)
{
    return REG(CHANNEL_SAR);
}
