#include "gesture.h"

static bool debounce(Debounce *state, bool raw, uint32_t now_ms)
{
    if (raw != state->candidate) {
        state->candidate = raw;
        state->changed_at = now_ms;
    } else if (raw != state->stable && now_ms - state->changed_at >= GESTURE_DEBOUNCE_MS) {
        state->stable = raw;
    }
    return state->stable;
}

static Gesture on_press(ButtonGesture *button, uint32_t now_ms)
{
    button->down = true;
    button->hold_sent = false;
    button->pressed_at = now_ms;
    if (button->tap_pending && now_ms - button->released_at <= GESTURE_DOUBLE_MS) {
        button->tap_pending = false;
        button->second_press = true;
        return GESTURE_DOUBLE;
    }
    return GESTURE_NONE;
}

static void on_release(ButtonGesture *button, uint32_t now_ms)
{
    button->down = false;
    if (!button->second_press && !button->hold_sent) {
        button->tap_pending = true;
        button->released_at = now_ms;
    }
    button->second_press = false;
}

Gesture button_gesture_update(ButtonGesture *button, bool raw_down, uint32_t now_ms)
{
    bool down = debounce(&button->debounce, raw_down, now_ms);
    if (down && !button->down) {
        return on_press(button, now_ms);
    }
    if (!down && button->down) {
        on_release(button, now_ms);
        return GESTURE_NONE;
    }
    if (down && !button->second_press && !button->hold_sent &&
        now_ms - button->pressed_at >= GESTURE_HOLD_MS) {
        button->hold_sent = true;
        return GESTURE_HOLD;
    }
    if (!down && button->tap_pending && now_ms - button->released_at > GESTURE_DOUBLE_MS) {
        button->tap_pending = false;
        return GESTURE_TAP;
    }
    return GESTURE_NONE;
}

int repeat_button_update(RepeatButton *button, bool raw_down, uint32_t now_ms)
{
    bool down = debounce(&button->debounce, raw_down, now_ms);
    if (!down) {
        button->down = false;
        return 0;
    }
    if (!button->down) {
        button->down = true;
        button->next_at = now_ms + REPEAT_DELAY_MS;
        return 1;
    }
    if ((int32_t)(now_ms - button->next_at) >= 0) {
        button->next_at += REPEAT_INTERVAL_MS;
        return 1;
    }
    return 0;
}

/* holds: a tap steps on release and a long press reports HOLD_START once, then HELD at the
   repeat rate. Without holds every press and repeat is a STEP. */
VolumeKey volume_key_update(RepeatButton *button, bool raw_down, uint32_t now_ms, bool holds)
{
    bool was_down = button->down;
    int fired = repeat_button_update(button, raw_down, now_ms);
    if (!holds) {
        return fired != 0 ? VOLUME_KEY_STEP : VOLUME_KEY_NONE;
    }
    if (!button->down) {
        bool tapped = was_down && !button->held;
        button->held = false;
        return tapped ? VOLUME_KEY_STEP : VOLUME_KEY_NONE;
    }
    if (fired != 0 && was_down) {
        bool first = !button->held;
        button->held = true;
        return first ? VOLUME_KEY_HOLD_START : VOLUME_KEY_HELD;
    }
    return VOLUME_KEY_NONE;
}
