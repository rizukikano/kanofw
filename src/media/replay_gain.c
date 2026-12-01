#include "replay_gain.h"

#include "tags.h"

enum {
    STEP_CENTIBELS = 100,
    TABLE_SIZE = (REPLAY_MAX_CENTIBELS - REPLAY_MIN_CENTIBELS) / STEP_CENTIBELS + 1
};

static const uint32_t AMPLITUDE[TABLE_SIZE] = {
    4135, 4640, 5206, 5841, 6554, 7353, 8250,
    9257, 10387, 11654, 13076, 14672, 16462, 18471,
    20724, 23253, 26090, 29274, 32846, 36854, 41350,
    46396, 52057, 58409, 65536, 73533, 82505, 92572,
};

uint32_t replay_gain_factor(int centibels)
{
    int clamped = centibels < REPLAY_MIN_CENTIBELS   ? REPLAY_MIN_CENTIBELS
                  : centibels > REPLAY_MAX_CENTIBELS ? REPLAY_MAX_CENTIBELS
                                                     : centibels;
    int offset = clamped - REPLAY_MIN_CENTIBELS;
    int index = offset / STEP_CENTIBELS;
    int fraction = offset % STEP_CENTIBELS;
    if (index + 1 >= TABLE_SIZE) {
        return AMPLITUDE[TABLE_SIZE - 1];
    }
    uint32_t low = AMPLITUDE[index];
    uint32_t high = AMPLITUDE[index + 1];
    return low + (high - low) * (uint32_t)fraction / STEP_CENTIBELS;
}

uint32_t replay_gain_for(int mode, uint8_t flags, int16_t track_centibels, int16_t album_centibels)
{
    bool track = (flags & TAG_GAIN_TRACK) != 0;
    bool album = (flags & TAG_GAIN_ALBUM) != 0;
    if (mode == REPLAY_TRACK && (track || album)) {
        return replay_gain_factor(track ? track_centibels : album_centibels);
    }
    if (mode == REPLAY_ALBUM && (track || album)) {
        return replay_gain_factor(album ? album_centibels : track_centibels);
    }
    return REPLAY_UNITY;
}
