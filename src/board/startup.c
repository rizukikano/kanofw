#include <stdint.h>

#include "lcd.h"
#include "regs.h"

#define STACK_TOP 0x03004000u
#define VECTOR_TABLE_ADDRESS 0x03050000u
#define AIRCR_CLEAR_ACTIVE 0x05FA0002u
#define ALL_INTERRUPTS 0xFFFFFFFFu
#define COLOR_CRASH 0xF800u

typedef void (*Handler)(void);

extern uint32_t bss_start;
extern uint32_t bss_end;

int main(void);
void reset_handler(void);
static void fault_handler(void);
static void ignore_handler(void);

__attribute__((section(".entry_vector"), used)) static const Handler ENTRY_VECTOR[2] = {
    (Handler)STACK_TOP,
    reset_handler,
};

__attribute__((section(".vector_table"), used, aligned(256))) static const Handler VECTORS[16] = {
    (Handler)STACK_TOP,
    reset_handler,
    fault_handler,
    fault_handler,
    fault_handler,
    fault_handler,
    fault_handler,
    0,
    0,
    0,
    0,
    ignore_handler,
    ignore_handler,
    0,
    ignore_handler,
    ignore_handler,
};

static void fault_handler(void)
{
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_CRASH);
    for (;;) {
    }
}

static void ignore_handler(void)
{
}

static void quiet_inherited_state(void)
{
    __asm__ volatile("cpsid i" ::: "memory");
    REG(SYSTICK_CTRL) = 0;
    REG(NVIC_ICER0) = ALL_INTERRUPTS;
    REG(NVIC_ICER1) = ALL_INTERRUPTS;
    REG(NVIC_ICPR0) = ALL_INTERRUPTS;
    REG(NVIC_ICPR1) = ALL_INTERRUPTS;
    REG(SCB_SHCSR) = 0;
    REG(SCB_AIRCR) = AIRCR_CLEAR_ACTIVE;
}

void reset_handler(void)
{
    quiet_inherited_state();
    for (volatile uint32_t *word = &bss_start; word < &bss_end; word++) {
        *word = 0;
    }
    REG(SCB_VTOR) = VECTOR_TABLE_ADDRESS;
    __asm__ volatile("dsb\n\tisb" ::: "memory");
    main();
    for (;;) {
    }
}
