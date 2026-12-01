#include "check.h"
#include "pcm_ring.h"

enum {
    FRAMES = 256
};

static uint32_t words[FRAMES * 2];
static int32_t left[FRAMES];
static int32_t right[FRAMES];

static void fill(int count, int32_t first)
{
    for (int index = 0; index < count; index++) {
        left[index] = first + index;
        right[index] = -(first + index);
    }
}

static void a_new_ring_is_silent_and_keeps_a_guard_free_of_writes(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    CHECK_EQ(pcm_ring_free(&ring), FRAMES - PCM_RING_GUARD_FRAMES);
    CHECK_EQ(pcm_ring_consumed(&ring), 0);
    for (int index = 0; index < FRAMES * 2; index++) {
        CHECK_EQ(words[index], 0);
    }
}

static void writes_interleave_left_then_right_and_shift_to_the_top_of_the_word(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    fill(3, 1);
    CHECK_EQ(pcm_ring_write(&ring, left, right, 3, 16), 3);
    CHECK_EQ(words[0], 1u << 16);
    CHECK_EQ(words[1], (uint32_t)-1 << 16);
    CHECK_EQ(words[4], 3u << 16);
    CHECK_EQ(ring.queued, 3);
}

static void writes_stop_when_the_ring_is_full(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    fill(FRAMES, 1);
    CHECK_EQ(pcm_ring_write(&ring, left, right, FRAMES, 0), FRAMES - PCM_RING_GUARD_FRAMES);
    CHECK_EQ(pcm_ring_free(&ring), 0);
    CHECK_EQ(pcm_ring_write(&ring, left, right, 10, 0), 0);
}

static void consumption_frees_space_clears_played_data_and_counts_frames(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    fill(100, 1);
    pcm_ring_write(&ring, left, right, 100, 0);
    pcm_ring_update(&ring, 40);
    CHECK_EQ(pcm_ring_consumed(&ring), 40);
    CHECK_EQ(ring.queued, 60);
    CHECK_EQ(ring.underruns, 0);
    CHECK_EQ(words[0], 0);
    CHECK_EQ(words[39 * 2], 0);
    CHECK_EQ(words[40 * 2], 41);
}

static void the_ring_wraps_without_losing_or_repeating_frames(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    int32_t next = 1;
    uint32_t read = 0;
    for (int round = 0; round < 40; round++) {
        fill(100, next);
        uint32_t wrote = pcm_ring_write(&ring, left, right, 100, 0);
        for (uint32_t index = 0; index < wrote; index++) {
            uint32_t frame = (ring.write + FRAMES - wrote + index) % FRAMES;
            CHECK_EQ(words[frame * 2], (uint32_t)(next + (int32_t)index));
        }
        next += (int32_t)wrote;
        read = (read + 70) % FRAMES;
        pcm_ring_update(&ring, read);
        CHECK_EQ(ring.underruns, 0);
        CHECK(pcm_ring_consumed(&ring) + ring.queued == ring.written_total);
    }
}

static void an_underrun_is_detected_and_restarts_with_a_guard(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    fill(30, 1);
    pcm_ring_write(&ring, left, right, 30, 0);
    pcm_ring_update(&ring, 100);
    CHECK_EQ(ring.underruns, 1);
    CHECK_EQ(ring.queued, 0);
    CHECK_EQ(ring.write, 100 + PCM_RING_GUARD_FRAMES);
    CHECK_EQ(ring.silence, PCM_RING_GUARD_FRAMES);
    CHECK_EQ(pcm_ring_consumed(&ring), 30);
    fill(5, 500);
    pcm_ring_write(&ring, left, right, 5, 0);
    CHECK_EQ(words[(100 + PCM_RING_GUARD_FRAMES) * 2], 500);
}

static void frames_after_an_underrun_restart_are_not_miscounted_as_a_second_underrun(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    fill(10, 1);
    pcm_ring_write(&ring, left, right, 10, 0);
    pcm_ring_update(&ring, 100);
    fill(20, 900);
    pcm_ring_write(&ring, left, right, 20, 0);
    pcm_ring_update(&ring, 100 + PCM_RING_GUARD_FRAMES + 5);
    CHECK_EQ(ring.underruns, 1);
    CHECK_EQ(ring.queued, 15);
    CHECK_EQ(pcm_ring_consumed(&ring), 15);
}

static void flush_empties_the_ring_and_restarts_counting_from_the_read_position(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    fill(100, 1);
    pcm_ring_write(&ring, left, right, 100, 0);
    pcm_ring_update(&ring, 30);
    pcm_ring_flush(&ring, 30);
    CHECK_EQ(ring.queued, 0);
    CHECK_EQ(ring.write, 30);
    CHECK_EQ(pcm_ring_consumed(&ring), 0);
    for (int index = 0; index < FRAMES * 2; index++) {
        CHECK_EQ(words[index], 0);
    }
    fill(10, 7);
    pcm_ring_write(&ring, left, right, 10, 0);
    pcm_ring_update(&ring, 35);
    CHECK_EQ(pcm_ring_consumed(&ring), 5);
    CHECK_EQ(ring.underruns, 0);
}

static void draining_exactly_to_empty_is_not_an_underrun(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    fill(50, 1);
    pcm_ring_write(&ring, left, right, 50, 0);
    pcm_ring_update(&ring, 50);
    CHECK_EQ(ring.underruns, 0);
    CHECK_EQ(ring.queued, 0);
    CHECK_EQ(pcm_ring_consumed(&ring), 50);
}

static void fade_out_ramps_to_silence_and_keeps_position_accounting(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    for (int index = 0; index < 150; index++) {
        left[index] = 1000000;
        right[index] = -1000000;
    }
    pcm_ring_write(&ring, left, right, 150, 0);
    pcm_ring_update(&ring, 10);
    uint64_t consumed_before = pcm_ring_consumed(&ring);
    pcm_ring_fade_out(&ring, 20, 40);
    CHECK_EQ(pcm_ring_consumed(&ring), consumed_before);
    CHECK_EQ(ring.queued, 60);
    CHECK_EQ(ring.write, 10 + 60);
    CHECK_EQ(words[(10 + 19) * 2], 1000000);
    int32_t previous = 1000000;
    for (int offset = 20; offset < 60; offset++) {
        int32_t value = (int32_t)words[(10 + offset) * 2];
        CHECK(value <= previous);
        CHECK_EQ((int32_t)words[(10 + offset) * 2 + 1], -value);
        previous = value;
    }
    CHECK(previous < 50000);
    for (int offset = 60; offset < 140; offset++) {
        CHECK_EQ(words[(10 + offset) * 2], 0);
    }
    fill(5, 77);
    pcm_ring_write(&ring, left, right, 5, 0);
    CHECK_EQ(words[(10 + 60) * 2], 77);
    pcm_ring_update(&ring, 10 + 62);
    CHECK_EQ(ring.underruns, 0);
    CHECK_EQ(pcm_ring_consumed(&ring), consumed_before + 62);
}

static void fade_out_with_less_audio_than_the_lead_changes_nothing(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    fill(10, 5);
    pcm_ring_write(&ring, left, right, 10, 0);
    pcm_ring_fade_out(&ring, 10, 30);
    CHECK_EQ(ring.queued, 10);
    CHECK_EQ(words[9 * 2], 14);
}

static void scale_changes_only_the_queued_audio_after_the_lead(void)
{
    PcmRing ring;
    pcm_ring_init(&ring, words, FRAMES);
    for (int index = 0; index < 40; index++) {
        left[index] = 40000000;
        right[index] = -80000000;
    }
    pcm_ring_write(&ring, left, right, 40, 0);
    pcm_ring_scale(&ring, 10, 1u << 15);
    CHECK_EQ(words[9 * 2], 40000000);
    CHECK_EQ(words[10 * 2], 20000000);
    CHECK_EQ((int32_t)words[39 * 2 + 1], -40000000);
    CHECK_EQ(words[40 * 2], 0);
    pcm_ring_scale(&ring, 10, 3u << 16);
    CHECK_EQ(words[10 * 2], 60000000);
    pcm_ring_scale(&ring, 10, 0xFFFFFFFFu);
    CHECK_EQ((int32_t)words[10 * 2], INT32_MAX);
    CHECK_EQ((int32_t)words[39 * 2 + 1], -INT32_MAX);
    CHECK_EQ(words[9 * 2], 40000000);
}

static void gain_follows_a_squared_curve_with_zero_only_at_zero(void)
{
    CHECK_EQ(pcm_gain_for_level(0, 30), 0);
    CHECK_EQ(pcm_gain_for_level(30, 30), 65536);
    CHECK_EQ(pcm_gain_for_level(99, 30), 65536);
    CHECK_EQ(pcm_gain_for_level(15, 30), 16384);
    CHECK(pcm_gain_for_level(1, 30) > 0);
    for (int level = 1; level < 30; level++) {
        CHECK(pcm_gain_for_level(level, 30) < pcm_gain_for_level(level + 1, 30));
    }
}

int main(void)
{
    a_new_ring_is_silent_and_keeps_a_guard_free_of_writes();
    writes_interleave_left_then_right_and_shift_to_the_top_of_the_word();
    writes_stop_when_the_ring_is_full();
    consumption_frees_space_clears_played_data_and_counts_frames();
    the_ring_wraps_without_losing_or_repeating_frames();
    an_underrun_is_detected_and_restarts_with_a_guard();
    frames_after_an_underrun_restart_are_not_miscounted_as_a_second_underrun();
    flush_empties_the_ring_and_restarts_counting_from_the_read_position();
    draining_exactly_to_empty_is_not_an_underrun();
    fade_out_ramps_to_silence_and_keeps_position_accounting();
    fade_out_with_less_audio_than_the_lead_changes_nothing();
    scale_changes_only_the_queued_audio_after_the_lead();
    gain_follows_a_squared_curve_with_zero_only_at_zero();
    return check_report();
}
