#include "check.h"
#include "gesture.h"

typedef struct Timeline {
    ButtonGesture button;
    uint32_t now;
    int taps;
    int doubles;
    int holds;
} Timeline;

static void run(Timeline *timeline, bool down, uint32_t milliseconds)
{
    for (uint32_t step = 0; step < milliseconds; step += 2) {
        Gesture gesture = button_gesture_update(&timeline->button, down, timeline->now);
        timeline->taps += gesture == GESTURE_TAP;
        timeline->doubles += gesture == GESTURE_DOUBLE;
        timeline->holds += gesture == GESTURE_HOLD;
        timeline->now += 2;
    }
}

static Timeline fresh(void)
{
    Timeline timeline = {0};
    timeline.now = 1000;
    run(&timeline, false, 50);
    return timeline;
}

static void short_press_is_one_tap_after_the_double_window(void)
{
    Timeline t = fresh();
    run(&t, true, 80);
    run(&t, false, 100);
    CHECK_EQ(t.taps, 0);
    run(&t, false, 300);
    CHECK_EQ(t.taps, 1);
    CHECK_EQ(t.doubles, 0);
    CHECK_EQ(t.holds, 0);
}

static void two_quick_presses_are_one_double_and_no_tap(void)
{
    Timeline t = fresh();
    run(&t, true, 80);
    run(&t, false, 120);
    run(&t, true, 80);
    run(&t, false, 600);
    CHECK_EQ(t.doubles, 1);
    CHECK_EQ(t.taps, 0);
}

static void two_slow_presses_are_two_taps(void)
{
    Timeline t = fresh();
    run(&t, true, 80);
    run(&t, false, 500);
    run(&t, true, 80);
    run(&t, false, 500);
    CHECK_EQ(t.taps, 2);
    CHECK_EQ(t.doubles, 0);
}

static void long_press_is_one_hold_and_no_tap(void)
{
    Timeline t = fresh();
    run(&t, true, 1500);
    run(&t, false, 600);
    CHECK_EQ(t.holds, 1);
    CHECK_EQ(t.taps, 0);
}

static void contact_bounce_shorter_than_debounce_is_ignored(void)
{
    Timeline t = fresh();
    for (int bounce = 0; bounce < 4; bounce++) {
        run(&t, true, 4);
        run(&t, false, 4);
    }
    run(&t, false, 600);
    CHECK_EQ(t.taps, 0);
    CHECK_EQ(t.doubles, 0);
}

static void bouncy_press_still_counts_as_one_tap(void)
{
    Timeline t = fresh();
    run(&t, true, 4);
    run(&t, false, 4);
    run(&t, true, 80);
    run(&t, false, 4);
    run(&t, true, 4);
    run(&t, false, 600);
    CHECK_EQ(t.taps, 1);
    CHECK_EQ(t.doubles, 0);
}

static void repeat_button_fires_once_then_repeats_while_held(void)
{
    RepeatButton button = {0};
    uint32_t now = 1000;
    int fired = 0;
    for (; now < 1050; now += 2) {
        fired += repeat_button_update(&button, true, now);
    }
    CHECK_EQ(fired, 1);
    for (; now < 1000 + 12 + REPEAT_DELAY_MS + 3 * REPEAT_INTERVAL_MS + 2; now += 2) {
        fired += repeat_button_update(&button, true, now);
    }
    CHECK_EQ(fired, 5);
    for (int step = 0; step < 50; step++, now += 2) {
        fired += repeat_button_update(&button, false, now);
    }
    CHECK_EQ(fired, 5);
}

static void player_keys_tap_steps_and_hold_repeats(void)
{
    RepeatButton button = {0};
    uint32_t now = 0;
    int steps = 0;
    int skips = 0;
    for (; now < 100; now += 5) {
        VolumeKey key = volume_key_update(&button, true, now, true);
        steps += key == VOLUME_KEY_STEP;
        skips += key == VOLUME_KEY_HELD;
    }
    CHECK(steps == 0 && skips == 0);
    for (; now < 200; now += 5) {
        steps += volume_key_update(&button, false, now, true) == VOLUME_KEY_STEP;
    }
    CHECK(steps == 1);
    int starts = 0;
    for (; now < 1500; now += 5) {
        VolumeKey key = volume_key_update(&button, true, now, true);
        steps += key == VOLUME_KEY_STEP;
        starts += key == VOLUME_KEY_HOLD_START;
        skips += key == VOLUME_KEY_HELD;
    }
    for (; now < 1600; now += 5) {
        steps += volume_key_update(&button, false, now, true) == VOLUME_KEY_STEP;
    }
    CHECK(steps == 1 && starts == 1 && skips > 1);
    int plain = 0;
    for (; now < 2300; now += 5) {
        plain += volume_key_update(&button, true, now, false) == VOLUME_KEY_STEP;
    }
    CHECK(plain > 2);
}

int main(void)
{
    short_press_is_one_tap_after_the_double_window();
    two_quick_presses_are_one_double_and_no_tap();
    two_slow_presses_are_two_taps();
    long_press_is_one_hold_and_no_tap();
    contact_bounce_shorter_than_debounce_is_ignored();
    bouncy_press_still_counts_as_one_tap();
    repeat_button_fires_once_then_repeats_while_held();
    player_keys_tap_steps_and_hold_repeats();
    return check_report();
}
