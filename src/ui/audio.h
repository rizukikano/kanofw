#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "eq_tables.h"

typedef struct AudioStats {
    uint32_t buffer_dropouts;
    uint32_t fifo_dropouts;
    uint32_t gap_ms;
    const char *region;
    uint32_t decode_percent;
    uint32_t card_percent;
    uint32_t cpu_mhz;
    uint32_t rate;
    uint32_t bits;
    bool core1;
} AudioStats;

void audio_stats(AudioStats *stats);
void audio_output(uint32_t *rate, uint32_t *bits);
bool audio_play_track(int track, uint32_t start_ms);
void audio_set_paused(bool paused);
void audio_seek_ms(uint32_t position_ms);
uint32_t audio_position_ms(void);
bool audio_track_ended(void);
void audio_set_volume(int volume);
void audio_set_eq(const EqSettings *settings);
void audio_set_replay_mode(int mode);
void audio_set_high_gain(bool high);
void audio_tick(uint32_t elapsed_ms);
