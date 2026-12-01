#include "pcm_ring.h"

void pcm_ring_init(PcmRing *ring, uint32_t *words, uint32_t frames)
{
    for (uint32_t index = 0; index < frames * 2; index++) {
        words[index] = 0;
    }
    *ring = (PcmRing){.words = words, .frames = frames, .write = 0};
}

static void clear_frames(PcmRing *ring, uint32_t first, uint32_t count)
{
    for (uint32_t offset = 0; offset < count; offset++) {
        uint32_t frame = (first + offset) % ring->frames;
        ring->words[frame * 2] = 0;
        ring->words[frame * 2 + 1] = 0;
    }
}

void pcm_ring_flush(PcmRing *ring, uint32_t read_frame)
{
    for (uint32_t index = 0; index < ring->frames * 2; index++) {
        ring->words[index] = 0;
    }
    ring->read_seen = read_frame % ring->frames;
    ring->write = ring->read_seen;
    ring->queued = 0;
    ring->silence = 0;
    ring->written_total = 0;
}

void pcm_ring_update(PcmRing *ring, uint32_t read_frame)
{
    read_frame %= ring->frames;
    uint32_t delta = (read_frame + ring->frames - ring->read_seen) % ring->frames;
    clear_frames(ring, ring->read_seen, delta);
    ring->read_seen = read_frame;
    uint32_t skipped = delta < ring->silence ? delta : ring->silence;
    ring->silence -= skipped;
    delta -= skipped;
    if (delta > ring->queued) {
        ring->underruns++;
        ring->queued = 0;
        ring->silence = PCM_RING_GUARD_FRAMES;
        ring->write = (read_frame + PCM_RING_GUARD_FRAMES) % ring->frames;
    } else {
        ring->queued -= delta;
    }
}

uint32_t pcm_ring_free(const PcmRing *ring)
{
    uint32_t used = ring->queued + ring->silence + PCM_RING_GUARD_FRAMES;
    return used < ring->frames ? ring->frames - used : 0;
}

uint32_t pcm_ring_write(PcmRing *ring, const int32_t *left, const int32_t *right, uint32_t count,
                        int shift)
{
    uint32_t room = pcm_ring_free(ring);
    count = count < room ? count : room;
    for (uint32_t index = 0; index < count; index++) {
        ring->words[ring->write * 2] = (uint32_t)left[index] << shift;
        ring->words[ring->write * 2 + 1] = (uint32_t)right[index] << shift;
        ring->write = (ring->write + 1) % ring->frames;
    }
    ring->queued += count;
    ring->written_total += count;
    return count;
}

uint64_t pcm_ring_consumed(const PcmRing *ring)
{
    return ring->written_total - ring->queued;
}
