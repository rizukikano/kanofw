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
#define MAILBOX_CHANNEL_0 0x1u

enum {
    REPLY_TIMEOUT_MS = 200,
    SAMPLE_MS = 100,
    STEP_Y = 300,
    STEP_H = 20,
    STEP_PAUSE_MS = 400,
    WORD_BYTES = 4
};

static void hold(void)
{
    REG(CORE1_RESET_CONTROL) = CORE1_HOLD;
}

static bool wait_for_reply(void)
{
    uint32_t start = millis();
    while ((REG(MAILBOX_B2A_STATUS) & MAILBOX_CHANNEL_0) == 0) {
        if (millis() - start >= REPLY_TIMEOUT_MS) {
            return false;
        }
    }
    REG(MAILBOX_B2A_STATUS) = MAILBOX_CHANNEL_0;
    return true;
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
        REG(EXTRA_RAM_BASE + offset) = CORE1_IMAGE[offset / WORD_BYTES];
    }
    REG(CORE1_SHARED_READY) = 0;
    REG(CORE1_SHARED_COUNTER) = 0;
    step("Core 1: 3 mailbox clear");
    REG(MAILBOX_B2A_STATUS) = MAILBOX_ALL_CHANNELS;
    REG(MAILBOX_A2B_STATUS) = MAILBOX_ALL_CHANNELS;
    REG(MAILBOX_B2A_ENABLE) = MAILBOX_ALL_CHANNELS;
    step("Core 1: 4 release reset");
    REG(CORE1_RESET_CONTROL) = CORE1_RUN;
    step("Core 1: 5 wait (bank 2)");
    bool ready = wait_for_ready();
    if (ready) {
        step("Core 1: 6 read bank 1");
        (void)REG(CORE1_BANK_1_PROBE);
        step("Core 1: 7 read bank 0");
        (void)REG(CORE1_BANK_0_PROBE);
    }
    step(ready ? "Core 1: 8 ready, mailbox" : "Core 1: 8 no ready mark");
    bool replied = wait_for_reply();
    Core1Probe result = ready ? CORE1_PROBE_RAN : replied ? CORE1_PROBE_BAD_REPLY
                                                          : CORE1_PROBE_NO_REPLY;
    if (result == CORE1_PROBE_RAN) {
        step("Core 1: 9 sample counter");
        uint32_t first = REG(CORE1_SHARED_COUNTER);
        delay_ms(SAMPLE_MS);
        uint32_t second = REG(CORE1_SHARED_COUNTER);
        *loops_per_second = (second - first) * (1000u / SAMPLE_MS);
        result = second != first ? CORE1_PROBE_RAN : CORE1_PROBE_STALLED;
    }
    step("Core 1: 10 hold");
    hold();
    step("Core 1: 11 check stopped");
    uint32_t after = REG(CORE1_SHARED_COUNTER);
    delay_ms(SAMPLE_MS);
    if (REG(CORE1_SHARED_COUNTER) != after) {
        result = CORE1_PROBE_STILL_RUNNING;
    }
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
