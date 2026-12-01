#include "core1.h"

#include "core1_image.h"
#include "device.h"
#include "format.h"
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

Core1Probe core1_probe(uint32_t *loops_per_second)
{
    *loops_per_second = 0;
    if (!extra_ram_enable() || CORE1_IMAGE_BYTES > CORE1_CODE_BYTES) {
        return CORE1_PROBE_NO_MEMORY;
    }
    hold();
    for (uint32_t offset = 0; offset < CORE1_IMAGE_BYTES; offset += WORD_BYTES) {
        REG(EXTRA_RAM_BASE + offset) = CORE1_IMAGE[offset / WORD_BYTES];
    }
    REG(CORE1_SHARED_READY) = 0;
    REG(CORE1_SHARED_COUNTER) = 0;
    REG(MAILBOX_B2A_STATUS) = MAILBOX_ALL_CHANNELS;
    REG(MAILBOX_A2B_STATUS) = MAILBOX_ALL_CHANNELS;
    REG(MAILBOX_B2A_ENABLE) = MAILBOX_ALL_CHANNELS;
    REG(CORE1_RESET_CONTROL) = CORE1_RUN;
    Core1Probe result = CORE1_PROBE_RAN;
    if (!wait_for_reply()) {
        result = REG(CORE1_SHARED_READY) == CORE1_READY_MAGIC ? CORE1_PROBE_RAN
                                                               : CORE1_PROBE_NO_REPLY;
    } else if (REG(CORE1_SHARED_READY) != CORE1_READY_MAGIC) {
        result = CORE1_PROBE_BAD_REPLY;
    }
    if (result == CORE1_PROBE_RAN) {
        uint32_t first = REG(CORE1_SHARED_COUNTER);
        delay_ms(SAMPLE_MS);
        uint32_t second = REG(CORE1_SHARED_COUNTER);
        *loops_per_second = (second - first) * (1000u / SAMPLE_MS);
        result = second != first ? CORE1_PROBE_RAN : CORE1_PROBE_STALLED;
    }
    hold();
    return result;
}

void device_core1_test(char *text, int capacity)
{
    static const char *const FAILURES[] = {"", "Memory not ready", "No reply", "Wrong reply",
                                           "Started, then stopped"};
    uint32_t loops = 0;
    Core1Probe result = core1_probe(&loops);
    if (result == CORE1_PROBE_RAN) {
        text_format(text, (size_t)capacity, "Runs, %u.%u M loops/s", (unsigned)(loops / 1000000u),
                    (unsigned)(loops / 100000u % 10u));
    } else {
        text_format(text, (size_t)capacity, "%s", FAILURES[result]);
    }
}
