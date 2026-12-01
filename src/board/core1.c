#include "core1.h"

#include "device.h"
#include "extra_ram.h"
#include "regs.h"
#include "timing.h"

#define CORE1_RESET_CONTROL (CRU_BASE + 0xCCu)
#define CORE1_HOLD 0x00040004u
#define CORE1_RUN 0x00040000u

enum {
    READY_TIMEOUT_MS = 200,
    SILENCE_TIMEOUT_MS = 2000,
    SMALLEST_IMAGE = 64
};

typedef enum Core1Status {
    CORE1_NOT_LOADED,
    CORE1_LOADED,
    CORE1_NO_FILE,
    CORE1_WRONG_FILE,
    CORE1_NO_ROOM,
    CORE1_NO_REPLY
} Core1Status;

static volatile Core1Control *const control = (volatile Core1Control *)(uintptr_t)CORE1_CONTROL_BASE;
static Core1Status status;
static uint32_t heard_ms;

static void barrier(void)
{
    __asm__ volatile("dmb" ::: "memory");
}

void core1_stop(void)
{
    REG(CORE1_RESET_CONTROL) = CORE1_HOLD;
}

void core1_load(Fat *fat, bool room)
{
    core1_stop();
    if (!room || !extra_ram_enable()) {
        status = CORE1_NO_ROOM;
        return;
    }
    FatEntry entry;
    if (!fat_find(fat, "/kanofw.c1", &entry) && !fat_find(fat, "/kanofw/kanofw.c1", &entry)) {
        status = CORE1_NO_FILE;
        return;
    }
    uint32_t *image = (uint32_t *)(uintptr_t)CORE1_DECODER_BASE;
    if (entry.size < SMALLEST_IMAGE || entry.size > CORE1_DECODER_BYTES ||
        fat_read(fat, &entry, 0, image, entry.size) != entry.size ||
        image[CORE1_VECTOR_MAGIC] != CORE1_DECODER_MAGIC ||
        image[CORE1_VECTOR_PROTOCOL] != CORE1_PROTOCOL) {
        status = CORE1_WRONG_FILE;
        return;
    }
    REG(EXTRA_RAM_BASE) = image[0];
    REG(EXTRA_RAM_BASE + 4u) = image[1];
    status = CORE1_LOADED;
}

bool core1_start(void)
{
    if (status != CORE1_LOADED) {
        return false;
    }
    core1_stop();
    control->ready = 0;
    control->posted = 0;
    control->finished = 0;
    control->read_posted = 0;
    control->read_finished = 0;
    barrier();
    REG(CORE1_RESET_CONTROL) = CORE1_RUN;
    uint32_t start = millis();
    while (control->ready != CORE1_READY_MAGIC) {
        if (millis() - start >= READY_TIMEOUT_MS) {
            core1_stop();
            status = CORE1_NO_REPLY;
            return false;
        }
    }
    return true;
}

void core1_post(uint32_t command, uint32_t argument, int32_t *left, int32_t *right,
                uint32_t capacity)
{
    control->command = command;
    control->argument = argument;
    control->left = (uint32_t)(uintptr_t)left;
    control->right = (uint32_t)(uintptr_t)right;
    control->capacity = capacity;
    barrier();
    control->posted = control->posted + 1u;
    heard_ms = millis();
}

Core1Poll core1_poll(const ByteSource *source, int32_t *result)
{
    uint32_t wanted = control->read_posted;
    if (wanted != control->read_finished) {
        barrier();
        control->read_ok = source->read(source->context, control->read_offset,
                                         (void *)(uintptr_t)control->read_buffer,
                                         control->read_length);
        barrier();
        control->read_finished = wanted;
        heard_ms = millis();
    }
    if (control->finished == control->posted) {
        barrier();
        *result = control->result;
        return CORE1_DONE;
    }
    if (millis() - heard_ms > SILENCE_TIMEOUT_MS) {
        core1_stop();
        status = CORE1_NO_REPLY;
        return CORE1_FAILED;
    }
    return CORE1_BUSY;
}

bool core1_call(uint32_t command, uint32_t argument, const ByteSource *source, int32_t *result)
{
    if (status != CORE1_LOADED) {
        return false;
    }
    core1_post(command, argument, 0, 0, 0);
    Core1Poll poll;
    while ((poll = core1_poll(source, result)) == CORE1_BUSY) {
    }
    return poll == CORE1_DONE;
}

const volatile Core1Control *core1_control(void)
{
    return control;
}

const char *device_core1_status(void)
{
    static const char *const TEXT[] = {"Not loaded", "FLAC decoder ready", "No kanofw.c1 on card",
                                       "kanofw.c1 is for another version", "No room",
                                       "Stopped answering"};
    return TEXT[status];
}
