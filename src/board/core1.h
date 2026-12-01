#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "core1_shared.h"
#include "fat.h"
#include "tags.h"

typedef enum Core1Poll {
    CORE1_BUSY,
    CORE1_DONE,
    CORE1_FAILED
} Core1Poll;

void core1_load(Fat *fat, bool room);
bool core1_start(void);
void core1_stop(void);
void core1_post(uint32_t command, uint32_t argument, int32_t *left, int32_t *right,
                uint32_t capacity);
Core1Poll core1_poll(const ByteSource *source, int32_t *result);
bool core1_call(uint32_t command, uint32_t argument, const ByteSource *source, int32_t *result);
const volatile Core1Control *core1_control(void);
