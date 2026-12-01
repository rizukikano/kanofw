#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "eq_tables.h"

bool audio_play_track(int track, uint32_t start_ms);
void audio_set_paused(bool paused);
void audio_seek_ms(uint32_t position_ms);
uint32_t audio_position_ms(void);
bool audio_track_ended(void);
void audio_set_volume(int volume);
void audio_set_eq(const EqSettings *settings);
void audio_set_replay_mode(int mode);
void audio_tick(uint32_t elapsed_ms);
