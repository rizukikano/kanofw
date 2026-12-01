#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    PCM_RING_GUARD_FRAMES = 64
};

typedef struct PcmRing {
    uint32_t *words;
    uint32_t frames;
    uint32_t write;
    uint32_t read_seen;
    uint32_t queued;
    uint32_t silence;
    uint64_t written_total;
    uint32_t underruns;
} PcmRing;

void pcm_ring_init(PcmRing *ring, uint32_t *words, uint32_t frames);
void pcm_ring_flush(PcmRing *ring, uint32_t read_frame);
void pcm_ring_update(PcmRing *ring, uint32_t read_frame);
uint32_t pcm_ring_free(const PcmRing *ring);
uint32_t pcm_ring_write(PcmRing *ring, const int32_t *left, const int32_t *right, uint32_t count,
                        int shift);
uint64_t pcm_ring_consumed(const PcmRing *ring);
