#include <stdint.h>

#include "core1_shared.h"

#define REG(address) (*(volatile uint32_t *)(uintptr_t)(address))
#define NVIC_ICER0 0xE000E180u
#define NVIC_ICPR0 0xE000E280u
#define SYSTICK_CTRL 0xE000E010u
#define SCB_VTOR 0xE000ED08u

typedef void (*Handler)(void);

void core1_reset(void);
void core1_idle(void);

__attribute__((section(".core1_vectors"), used)) static const Handler VECTORS[16] = {
    (Handler)CORE1_STACK_TOP, core1_reset, core1_idle, core1_idle, core1_idle, core1_idle,
    core1_idle, 0, 0, 0, 0, core1_idle, core1_idle, 0, core1_idle, core1_idle,
};

void core1_idle(void)
{
    for (;;) {
        __asm__ volatile("wfi");
    }
}

void core1_reset(void)
{
    __asm__ volatile("cpsid i" ::: "memory");
    REG(SYSTICK_CTRL) = 0;
    REG(NVIC_ICER0) = 0xFFFFFFFFu;
    REG(NVIC_ICPR0) = 0xFFFFFFFFu;
    REG(SCB_VTOR) = CORE1_CODE_BASE;
    REG(CORE1_SHARED_COUNTER) = 0;
    REG(CORE1_SHARED_READY) = CORE1_READY_MAGIC;
    REG(CORE1_MAILBOX_B2A_COMMAND) = CORE1_READY_COMMAND;
    REG(CORE1_MAILBOX_B2A_DATA) = 0;
    for (uint32_t count = 1; count <= CORE1_PROBE_COUNT; count++) {
        REG(CORE1_SHARED_COUNTER) = count;
    }
    REG(CORE1_SHARED_IDLE) = CORE1_IDLE_MAGIC;
    core1_idle();
}
