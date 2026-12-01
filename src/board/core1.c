#include "core1.h"

#include "core1_image.h"
#include "device.h"
#include "format.h"
#include "lcd.h"
#include "core1_shared.h"
#include "extra_ram.h"
#include "regs.h"
#include "timing.h"

#define CORE1_RESET_CONTROL (CRU_BASE + 0xCCu)
#define CORE1_HOLD 0x00040004u
#define CORE1_RUN 0x00040000u
#define MAILBOX_A2B_STATUS 0x40110004u
#define MAILBOX_B2A_ENABLE 0x40110028u
#define MAILBOX_B2A_STATUS 0x4011002Cu
#define MAILBOX_ALL_CHANNELS 0xFu

enum {
    REPLY_TIMEOUT_MS = 200,
    SAMPLE_MS = 100,
    IDLE_TIMEOUT_MS = 8000,
    STEP_Y = 300,
    STEP_H = 20,
    STEP_PAUSE_MS = 400,
    WORD_BYTES = 4
};

static void hold(void)
{
    REG(CORE1_RESET_CONTROL) = CORE1_HOLD;
}

static void step(const char *text)
{
    lcd_fill_rect(0, STEP_Y, LCD_WIDTH, STEP_H, 0);
    lcd_draw_text(8, STEP_Y + 2, text, 0xFFFF, 0);
    delay_ms(STEP_PAUSE_MS);
}

static bool wait_for_ready(void)
{
    uint32_t start = millis();
    while (REG(CORE1_SHARED_READY) != CORE1_READY_MAGIC) {
        if (millis() - start >= REPLY_TIMEOUT_MS) {
            return false;
        }
    }
    return true;
}

Core1Probe core1_probe(uint32_t *loops_per_second)
{
    *loops_per_second = 0;
    step("Core 1: 1 memory");
    if (!extra_ram_enable() || CORE1_IMAGE_BYTES > CORE1_CODE_BYTES) {
        return CORE1_PROBE_NO_MEMORY;
    }
    hold();
    step("Core 1: 2 copy program");
    for (uint32_t offset = 0; offset < CORE1_IMAGE_BYTES; offset += WORD_BYTES) {
        REG(CORE1_CODE_BASE + offset) = CORE1_IMAGE[offset / WORD_BYTES];
    }
    REG(EXTRA_RAM_BASE) = CORE1_IMAGE[0];
    REG(EXTRA_RAM_BASE + WORD_BYTES) = CORE1_IMAGE[1];
    REG(CORE1_SHARED_READY) = 0;
    REG(CORE1_SHARED_COUNTER) = 0;
    REG(CORE1_SHARED_IDLE) = 0;
    step("Core 1: 3 mailbox clear");
    REG(MAILBOX_B2A_STATUS) = MAILBOX_ALL_CHANNELS;
    REG(MAILBOX_A2B_STATUS) = MAILBOX_ALL_CHANNELS;
    REG(MAILBOX_B2A_ENABLE) = MAILBOX_ALL_CHANNELS;
    step("Core 1: 4 release reset");
    REG(CORE1_RESET_CONTROL) = CORE1_RUN;
    if (!wait_for_ready()) {
        hold();
        step("Core 1: no ready mark");
        return CORE1_PROBE_NO_REPLY;
    }
    uint32_t first = REG(CORE1_SHARED_COUNTER);
    delay_ms(SAMPLE_MS);
    uint32_t second = REG(CORE1_SHARED_COUNTER);
    *loops_per_second = (second - first) * (1000u / SAMPLE_MS);
    char text[40];
    text_format(text, sizeof text, "Core 1: 5 %u.%u M loops/s, wait",
                (unsigned)(*loops_per_second / 1000000u),
                (unsigned)(*loops_per_second / 100000u % 10u));
    step(text);
    step("Core 1: 6 running, read bank 0");
    (void)REG(CORE1_BANK_0_PROBE);
    step("Core 1: 7 bank 0 readable while running");
    uint32_t start = millis();
    while (REG(CORE1_SHARED_IDLE) != CORE1_IDLE_MAGIC && millis() - start < IDLE_TIMEOUT_MS) {
    }
    Core1Probe result = CORE1_PROBE_RAN;
    if (REG(CORE1_SHARED_IDLE) != CORE1_IDLE_MAGIC) {
        result = CORE1_PROBE_STALLED;
        step("Core 1: 8 never went idle");
    }
    hold();
    step("Core 1: 8 held, read bank 0");
    (void)REG(CORE1_BANK_0_PROBE);
    step("Core 1: done");
    return result;
}

void device_core1_test(char *text, int capacity)
{
    static const char *const FAILURES[] = {"", "Memory not ready", "No reply", "Wrong reply",
                                           "Started, then stopped", "Would not stop"};
    uint32_t loops = 0;
    Core1Probe result = core1_probe(&loops);
    if (result == CORE1_PROBE_RAN) {
        text_format(text, (size_t)capacity, "Runs, %u.%u M loops/s", (unsigned)(loops / 1000000u),
                    (unsigned)(loops / 100000u % 10u));
    } else {
        text_format(text, (size_t)capacity, "%s", FAILURES[result]);
    }
}

static volatile uint32_t main_ram_word;

static uint32_t read_time_ns(volatile const uint32_t *word)
{
    enum { READS = 200000 };
    uint32_t sum = 0;
    uint32_t started = micros();
    for (uint32_t index = 0; index < READS; index++) {
        sum += *word;
    }
    uint32_t elapsed = micros() - started;
    main_ram_word = sum;
    return elapsed * 1000u / READS;
}

void device_memory_test(char *text, int capacity)
{
    uint32_t main_ns = read_time_ns(&main_ram_word);
    uint32_t extra_ns = read_time_ns((volatile const uint32_t *)CORE1_BANK_1_PROBE);
    text_format(text, (size_t)capacity, "Main %u ns, core 1 RAM %u ns", (unsigned)main_ns,
                (unsigned)extra_ns);
}
