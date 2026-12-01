#pragma once

#include <stdbool.h>
#include <stdint.h>

#define EXTRA_RAM_BASE 0x01000000u
#define EXTRA_RAM_BYTES 0x00060000u

typedef struct ExtraRamTest {
    bool powered;
    bool works;
    uint32_t failed_at;
} ExtraRamTest;

bool extra_ram_enable(void);
ExtraRamTest extra_ram_test(void);
