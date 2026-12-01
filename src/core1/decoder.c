#include <stddef.h>
#include <stdint.h>

#include "core1_shared.h"
#include "flac.h"

#define REG(address) (*(volatile uint32_t *)(uintptr_t)(address))
#define NVIC_ICER0 0xE000E180u
#define NVIC_ICPR0 0xE000E280u
#define SYSTICK_CTRL 0xE000E010u
#define SCB_VTOR 0xE000ED08u
#define DEMCR 0xE000EDFCu
#define DWT_CTRL 0xE0001000u
#define DWT_CYCCNT 0xE0001004u
#define DEMCR_TRACE 0x01000000u
#define DWT_COUNT_CYCLES 0x1u

typedef void (*Handler)(void);

void core1_reset(void);
void core1_idle(void);

extern uint32_t core1_bss_start;
extern uint32_t core1_bss_end;

__attribute__((section(".core1_vectors"), used)) static const Handler VECTORS[16] = {
    (Handler)CORE1_CONTROL_BASE, core1_reset, core1_idle, core1_idle, core1_idle, core1_idle,
    core1_idle, (Handler)CORE1_DECODER_MAGIC, (Handler)CORE1_PROTOCOL, 0, 0, core1_idle,
    core1_idle, 0, core1_idle, core1_idle,
};

static volatile Core1Control *const control = (volatile Core1Control *)(uintptr_t)CORE1_CONTROL_BASE;
static FlacStream stream;
static ByteSource source;

void *memset(void *destination, int value, size_t count)
{
    uint8_t *bytes = destination;
    while (count-- > 0) {
        *bytes++ = (uint8_t)value;
    }
    return destination;
}

void *memcpy(void *destination, const void *from, size_t count)
{
    uint8_t *to = destination;
    const uint8_t *bytes = from;
    while (count-- > 0) {
        *to++ = *bytes++;
    }
    return destination;
}

static void barrier(void)
{
    __asm__ volatile("dmb" ::: "memory");
}

void core1_idle(void)
{
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static bool read_from_core0(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    (void)context;
    control->read_offset = offset;
    control->read_length = length;
    control->read_buffer = (uint32_t)(uintptr_t)buffer;
    uint32_t request = control->read_posted + 1u;
    uint32_t started = REG(DWT_CYCCNT);
    barrier();
    control->read_posted = request;
    while (control->read_finished != request) {
    }
    control->wait_cycles += REG(DWT_CYCCNT) - started;
    barrier();
    return control->read_ok != 0;
}

static int32_t open_stream(void)
{
    source = (ByteSource){read_from_core0, NULL, control->argument};
    if (!flac_open(&stream, &source) || stream.channels > 2) {
        return -1;
    }
    control->sample_rate = stream.sample_rate;
    control->total_low = (uint32_t)stream.total_samples;
    control->total_high = (uint32_t)(stream.total_samples >> 32);
    control->audio_offset = stream.audio_offset;
    control->channels = stream.channels;
    control->bits = stream.bits;
    return 1;
}

static int32_t run(uint32_t command)
{
    switch (command) {
    case CORE1_OPEN:
        return open_stream();
    case CORE1_SEEK:
        flac_seek_bytes(&stream, control->argument);
        return 0;
    case CORE1_BLOCK:
        return flac_read_block(&stream, (int32_t *)(uintptr_t)control->left,
                               (int32_t *)(uintptr_t)control->right, (int)control->capacity);
    default:
        return -1;
    }
}

void core1_reset(void)
{
    __asm__ volatile("cpsid i" ::: "memory");
    REG(SYSTICK_CTRL) = 0;
    REG(NVIC_ICER0) = 0xFFFFFFFFu;
    REG(NVIC_ICPR0) = 0xFFFFFFFFu;
    REG(SCB_VTOR) = CORE1_DECODER_BASE;
    for (uint32_t *word = &core1_bss_start; word < &core1_bss_end; word++) {
        *word = 0;
    }
    REG(DEMCR) |= DEMCR_TRACE;
    REG(DWT_CYCCNT) = 0;
    REG(DWT_CTRL) |= DWT_COUNT_CYCLES;
    control->busy_cycles = 0;
    control->wait_cycles = 0;
    uint32_t seen = control->posted;
    barrier();
    control->ready = CORE1_READY_MAGIC;
    for (;;) {
        uint32_t posted = control->posted;
        if (posted == seen) {
            continue;
        }
        seen = posted;
        barrier();
        uint32_t started = REG(DWT_CYCCNT);
        control->result = run(control->command);
        control->busy_cycles += REG(DWT_CYCCNT) - started;
        barrier();
        control->finished = posted;
    }
}
