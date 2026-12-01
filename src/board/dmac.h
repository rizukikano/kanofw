#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct DmaItem {
    uint32_t source;
    uint32_t destination;
    uint32_t next;
    uint32_t control_low;
    uint32_t control_high;
    uint32_t unused;
} DmaItem;

enum {
    DMA_MAX_BLOCK_WORDS = 4088
};

bool dmac_present(void);
bool dmac_start_ring(const DmaItem *items, uint32_t count);
void dmac_stop(void);
uint32_t dmac_source(void);
