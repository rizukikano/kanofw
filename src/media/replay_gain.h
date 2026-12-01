#pragma once

#include <stdint.h>

enum {
    REPLAY_OFF,
    REPLAY_TRACK,
    REPLAY_ALBUM,
    REPLAY_MODES,
    REPLAY_UNITY = 65536,
    REPLAY_MIN_CENTIBELS = -2400,
    REPLAY_MAX_CENTIBELS = 300
};

uint32_t replay_gain_factor(int centibels);
uint32_t replay_gain_for(int mode, uint8_t flags, int16_t track_centibels, int16_t album_centibels);
