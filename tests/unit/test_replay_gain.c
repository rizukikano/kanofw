#include <math.h>

#include "check.h"
#include "replay_gain.h"
#include "tags.h"

static void whole_decibels_hit_the_table_exactly(void)
{
    CHECK_EQ(replay_gain_factor(0), REPLAY_UNITY);
    CHECK_EQ(replay_gain_factor(-600), 32846);
    CHECK_EQ(replay_gain_factor(-2000), 6554);
    CHECK_EQ(replay_gain_factor(300), 92572);
}

static void fractions_stay_within_two_hundredths_of_a_decibel(void)
{
    for (int centibels = REPLAY_MIN_CENTIBELS; centibels <= REPLAY_MAX_CENTIBELS; centibels += 7) {
        double wanted = 65536.0 * pow(10.0, centibels / 2000.0);
        double got = (double)replay_gain_factor(centibels);
        CHECK(fabs(20.0 * log10(got / wanted)) < 0.02);
    }
}

static void gain_rises_with_the_value_and_is_clamped_at_both_ends(void)
{
    uint32_t last = 0;
    for (int centibels = -3000; centibels <= 1000; centibels += 13) {
        uint32_t factor = replay_gain_factor(centibels);
        CHECK(factor >= last);
        last = factor;
    }
    CHECK_EQ(replay_gain_factor(-5000), replay_gain_factor(REPLAY_MIN_CENTIBELS));
    CHECK_EQ(replay_gain_factor(2500), replay_gain_factor(REPLAY_MAX_CENTIBELS));
}

static void mode_picks_track_or_album_with_a_fallback_to_the_other(void)
{
    uint8_t both = TAG_GAIN_TRACK | TAG_GAIN_ALBUM;
    CHECK_EQ(replay_gain_for(REPLAY_OFF, both, -600, -200), REPLAY_UNITY);
    CHECK_EQ(replay_gain_for(REPLAY_TRACK, both, -600, -200), replay_gain_factor(-600));
    CHECK_EQ(replay_gain_for(REPLAY_ALBUM, both, -600, -200), replay_gain_factor(-200));
    CHECK_EQ(replay_gain_for(REPLAY_ALBUM, TAG_GAIN_TRACK, -600, 0), replay_gain_factor(-600));
    CHECK_EQ(replay_gain_for(REPLAY_TRACK, TAG_GAIN_ALBUM, 0, -200), replay_gain_factor(-200));
    CHECK_EQ(replay_gain_for(REPLAY_TRACK, 0, -600, -200), REPLAY_UNITY);
    CHECK_EQ(replay_gain_for(REPLAY_ALBUM, 0, 0, 0), REPLAY_UNITY);
}

int main(void)
{
    whole_decibels_hit_the_table_exactly();
    fractions_stay_within_two_hundredths_of_a_decibel();
    gain_rises_with_the_value_and_is_clamped_at_both_ends();
    mode_picks_track_or_album_with_a_fallback_to_the_other();
    return check_report();
}
