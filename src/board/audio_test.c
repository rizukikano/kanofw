#include "audio_test.h"

#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "dac.h"
#include "format.h"
#include "i2c.h"
#include "keys.h"
#include "lcd.h"
#include "timing.h"

#define COLOR_BACKGROUND 0x0000u
#define COLOR_BANNER 0x2104u
#define COLOR_TEXT 0xFFFFu
#define COLOR_DIM 0xAD55u
#define COLOR_GOOD 0x07E0u
#define COLOR_BAD 0xF800u

enum {
    MARGIN = 8,
    LINE = 19,
    FIRST_LINE = 34,
    SAMPLE_RATE = 44100,
    PERIOD_SAMPLES = 100,
    STEPS = 3,
    STEP_MS = 1800,
    RAMP_STEP = 6,
    RAMP_SAMPLES = 90,
    POWER_OFF_HOLD_MS = 1500
};

static const int16_t TONE[PERIOD_SAMPLES] = {
    0, 565, 1128, 1686, 2238, 2781, 3313, 3832, 4336, 4822,
    5290, 5737, 6161, 6561, 6935, 7281, 7599, 7887, 8143, 8368,
    8560, 8717, 8841, 8929, 8982, 9000, 8982, 8929, 8841, 8717,
    8560, 8368, 8143, 7887, 7599, 7281, 6935, 6561, 6161, 5737,
    5290, 4822, 4336, 3832, 3313, 2781, 2238, 1686, 1128, 565,
    0, -565, -1128, -1686, -2238, -2781, -3313, -3832, -4336, -4822,
    -5290, -5737, -6161, -6561, -6935, -7281, -7599, -7887, -8143, -8368,
    -8560, -8717, -8841, -8929, -8982, -9000, -8982, -8929, -8841, -8717,
    -8560, -8368, -8143, -7887, -7599, -7281, -6935, -6561, -6161, -5737,
    -5290, -4822, -4336, -3832, -3313, -2781, -2238, -1686, -1128, -565,
};

static const uint8_t LEVELS[STEPS] = {10, 18, 26};
static const char *const STATUS_TEXT[] = {"ok", "no reply from DAC", "DAC not ready",
                                          "DAC setup failed"};

static int line;

static void say(const char *text, uint16_t color)
{
    lcd_draw_text(MARGIN, FIRST_LINE + line * LINE, text, color, COLOR_BACKGROUND);
    line++;
}

static void feed_samples(uint32_t count, uint32_t *phase)
{
    for (uint32_t index = 0; index < count; index++) {
        while (!i2s_fifo_has_room()) {
        }
        uint32_t sample = (uint32_t)(int32_t)TONE[*phase] << 16;
        i2s_push(sample);
        while (!i2s_fifo_has_room()) {
        }
        i2s_push(sample);
        *phase = (*phase + 1) % PERIOD_SAMPLES;
    }
}

static void ramp_to(uint8_t *volume, uint8_t target, uint32_t *phase)
{
    uint8_t current = *volume;
    while (current != target) {
        current = current > target ? (uint8_t)(current - target > RAMP_STEP ? current - RAMP_STEP : target)
                                   : (uint8_t)(target - current > RAMP_STEP ? current + RAMP_STEP : target);
        dac_set_volume_value(current);
        feed_samples(RAMP_SAMPLES, phase);
    }
    *volume = current;
}

static void play_tone(uint32_t *phase, uint32_t milliseconds)
{
    uint32_t start = millis();
    while (millis() - start < milliseconds) {
        feed_samples(PERIOD_SAMPLES, phase);
    }
}

static void wait_for_power_off(void)
{
    bool armed = false;
    uint32_t since = 0;
    for (;;) {
        Keys keys = keys_poll();
        uint32_t now = millis();
        if (!keys.power) {
            armed = true;
            since = now;
        } else if (armed && now - since >= POWER_OFF_HOLD_MS) {
            board_power_off();
        }
        delay_ms(5);
    }
}

static void report_step(int step)
{
    char text[48];
    text_format(text, sizeof text, "Tone %u of %u (volume level %u)", (unsigned)(step + 1), STEPS,
                (unsigned)LEVELS[step]);
    say(text, COLOR_TEXT);
}

void audio_test_run(void)
{
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BACKGROUND);
    lcd_fill_rect(0, 0, LCD_WIDTH, 28, COLOR_BANNER);
    lcd_draw_text(MARGIN, 6, "AUDIO TEST (hold Power to exit)", COLOR_TEXT, COLOR_BANNER);
    lcd_backlight(true);
    say("Plug in headphones. Quiet start.", COLOR_DIM);
    say("Starting DAC...", COLOR_DIM);
    DacStatus status = dac_start(SAMPLE_RATE);
    if (status != DAC_OK) {
        char text[48];
        text_format(text, sizeof text, "DAC: %s (I2C stage %u)", STATUS_TEXT[status],
                    (unsigned)i2c_last_stage());
        say(text, COLOR_BAD);
        wait_for_power_off();
    }
    char text[48];
    text_format(text, sizeof text, "DAC ready, device id 0x%u", (unsigned)dac_device_id());
    say(text, COLOR_GOOD);
    uint32_t phase = 0;
    uint8_t volume = DAC_MUTED;
    dac_output_on();
    feed_samples(RAMP_SAMPLES, &phase);
    for (int step = 0; step < STEPS; step++) {
        report_step(step);
        ramp_to(&volume, dac_volume_for_level(LEVELS[step]), &phase);
        play_tone(&phase, STEP_MS);
    }
    ramp_to(&volume, DAC_MUTED, &phase);
    say("Done. Did you hear 3 beeps (441 Hz)?", COLOR_GOOD);
    dac_stop();
    wait_for_power_off();
}
