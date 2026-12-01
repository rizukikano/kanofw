#include "cru.h"

#include "regs.h"

#define CRU_GATE_BASE (CRU_BASE + 0x80u)
#define CRU_RESET_BASE (CRU_BASE + 0xC0u)

enum {
    BITS_PER_REGISTER = 16
};

static void masked_bit(uint32_t base, uint32_t id, bool set)
{
    uint32_t bit = id % BITS_PER_REGISTER;
    REG(base + 4u * (id / BITS_PER_REGISTER)) = (1u << (bit + BITS_PER_REGISTER)) | (set ? 1u << bit : 0u);
}

void cru_gate(uint32_t id, bool clock_on)
{
    masked_bit(CRU_GATE_BASE, id, !clock_on);
}

void cru_reset(uint32_t id, bool held)
{
    masked_bit(CRU_RESET_BASE, id, held);
}

void cru_write(uint32_t offset, uint32_t value)
{
    REG(CRU_BASE + offset) = value;
}
