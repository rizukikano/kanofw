#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "format.h"
#include "input_test.h"
#include "keys.h"
#include "lcd.h"
#include "timing.h"

#define COLOR_BACKGROUND 0x0841u
#define COLOR_BANNER 0x2D7Fu
#define COLOR_OFF 0x2104u
#define COLOR_BAR 0xFFFFu
#define COLOR_TEXT 0xFFFFu

enum {
    MARGIN = 12,
    BANNER_HEIGHT = 30,
    KEY_BOX_Y = 50,
    KEY_BOX_SIZE = 48,
    KEY_BOX_STRIDE = 57,
    ADC_BAR_Y = 120,
    ADC_BAR_HEIGHT = 24,
    ADC_BAR_WIDTH = LCD_WIDTH - 2 * MARGIN,
    ADC_MAX = 1023,
    ADC_TEXT_Y = 160,
    ADC_TEXT_SCALE = 6,
    WHEEL_Y = 240,
    WHEEL_HEIGHT = 24,
    WHEEL_SLOTS = 24,
    WHEEL_SLOT_WIDTH = ADC_BAR_WIDTH / WHEEL_SLOTS,
    WHEEL_TEXT_Y = 280,
    WHEEL_TEXT_SCALE = 4,
    POWER_OFF_HOLD_MS = 1500,
    LOOP_DELAY_MS = 2,
    TITLE_Y = 6,
    KEY_LABEL_Y = KEY_BOX_Y + KEY_BOX_SIZE + 2,
    ADC_LABEL_X = MARGIN + 90,
    ADC_LABEL_Y = ADC_TEXT_Y + 8,
    WHEEL_LABEL_Y = WHEEL_Y - 22
};

typedef struct Screen {
    Keys keys;
    int wheel_position;
} Screen;

static const uint16_t KEY_COLORS[4] = {0x07E0, 0x07FF, 0xFFE0, 0xF800};
static const char *const KEY_LABELS[4] = {"VOL+", "VOL-", "OK", "PWR"};

static bool key_pressed(const Keys *keys, int index)
{
    const bool states[4] = {keys->volume_up, keys->volume_down, keys->ok, keys->power};
    return states[index];
}

static int key_box_x(int index)
{
    return MARGIN + index * KEY_BOX_STRIDE;
}

static void draw_key_box(const Keys *keys, int index)
{
    uint16_t color = key_pressed(keys, index) ? KEY_COLORS[index] : COLOR_OFF;
    lcd_fill_rect(key_box_x(index), KEY_BOX_Y, KEY_BOX_SIZE, KEY_BOX_SIZE, color);
}

static void draw_adc(uint16_t adc)
{
    int lit = adc * ADC_BAR_WIDTH / ADC_MAX;
    lcd_fill_rect(MARGIN, ADC_BAR_Y, lit, ADC_BAR_HEIGHT, COLOR_BAR);
    lcd_fill_rect(MARGIN + lit, ADC_BAR_Y, ADC_BAR_WIDTH - lit, ADC_BAR_HEIGHT, COLOR_OFF);
    lcd_draw_hex(MARGIN, ADC_TEXT_Y, adc, 3, ADC_TEXT_SCALE, COLOR_TEXT, COLOR_BACKGROUND);
}

static int wheel_slot(int position)
{
    int slot = position % WHEEL_SLOTS;
    return slot < 0 ? slot + WHEEL_SLOTS : slot;
}

static void draw_wheel(int position)
{
    lcd_fill_rect(MARGIN, WHEEL_Y, ADC_BAR_WIDTH, WHEEL_HEIGHT, COLOR_OFF);
    lcd_fill_rect(MARGIN + wheel_slot(position) * WHEEL_SLOT_WIDTH, WHEEL_Y, WHEEL_SLOT_WIDTH,
                  WHEEL_HEIGHT, COLOR_BANNER);
    lcd_draw_hex(MARGIN, WHEEL_TEXT_Y, (uint32_t)position & 0xFFFFu, 4, WHEEL_TEXT_SCALE,
                 COLOR_TEXT, COLOR_BACKGROUND);
}

static void draw_everything(const Screen *screen)
{
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, COLOR_BACKGROUND);
    lcd_fill_rect(0, 0, LCD_WIDTH, BANNER_HEIGHT, COLOR_BANNER);
    char title[40];
    text_format(title, sizeof title, "KANOFW INPUT TEST \xE2\x80\xA2 %u MHz",
                (unsigned)timing_core_mhz());
    lcd_draw_text(MARGIN, TITLE_Y, title, COLOR_TEXT, COLOR_BANNER);
    for (int index = 0; index < 4; index++) {
        lcd_draw_text(key_box_x(index), KEY_LABEL_Y, KEY_LABELS[index], COLOR_TEXT,
                      COLOR_BACKGROUND);
    }
    lcd_draw_text(ADC_LABEL_X, ADC_LABEL_Y, "raw key ADC", COLOR_TEXT, COLOR_BACKGROUND);
    lcd_draw_text(MARGIN, WHEEL_LABEL_Y, "scroll wheel", COLOR_TEXT, COLOR_BACKGROUND);
    for (int index = 0; index < 4; index++) {
        draw_key_box(&screen->keys, index);
    }
    draw_adc(screen->keys.adc);
    draw_wheel(screen->wheel_position);
}

static void redraw_changes(const Screen *before, const Screen *after)
{
    for (int index = 0; index < 4; index++) {
        if (key_pressed(&before->keys, index) != key_pressed(&after->keys, index)) {
            draw_key_box(&after->keys, index);
        }
    }
    if (before->keys.adc != after->keys.adc) {
        draw_adc(after->keys.adc);
    }
    if (before->wheel_position != after->wheel_position) {
        draw_wheel(after->wheel_position);
    }
}

static void power_off_when_held(const Keys *keys, uint32_t now_ms)
{
    static bool armed;
    static uint32_t pressed_since;
    if (!keys->power) {
        armed = true;
        pressed_since = now_ms;
    } else if (armed && now_ms - pressed_since >= POWER_OFF_HOLD_MS) {
        board_power_off();
    }
}

void input_test_run(void)
{
    Screen screen = {.keys = keys_poll(), .wheel_position = 0};
    draw_everything(&screen);
    lcd_backlight(true);
    for (;;) {
        Screen next = screen;
        next.keys = keys_poll();
        next.wheel_position += keys_take_wheel_steps();
        power_off_when_held(&next.keys, millis());
        redraw_changes(&screen, &next);
        screen = next;
        delay_ms(LOOP_DELAY_MS);
    }
}
