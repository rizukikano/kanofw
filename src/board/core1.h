#pragma once

#include <stdint.h>

typedef enum Core1Probe {
    CORE1_PROBE_RAN,
    CORE1_PROBE_NO_MEMORY,
    CORE1_PROBE_NO_REPLY,
    CORE1_PROBE_BAD_REPLY,
    CORE1_PROBE_STALLED,
    CORE1_PROBE_STILL_RUNNING
} Core1Probe;

Core1Probe core1_probe(uint32_t *loops_per_second);
