#include "lcd.h"

#include "battery.h"
#include "cru.h"
#include "gfx.h"
#include "gpio.h"
#include "regs.h"
#include "timing.h"

#define LCD_RD (1u << 12)
#define LCD_CS (1u << 15)
#define LCD_DATA_SHIFT 16
#define LCD_DATA_MASK (0xFFu << LCD_DATA_SHIFT)
#define LCD_WR (1u << 24)
#define LCD_DC (1u << 25)
#define LCD_BUS_BITS (LCD_RD | LCD_CS | LCD_DATA_MASK | LCD_WR | LCD_DC)

#define PWM_BASE 0x400F0000u
#define PWM_COUNTER (PWM_BASE + 0x0u)
#define PWM_PERIOD (PWM_BASE + 0x4u)
#define PWM_DUTY (PWM_BASE + 0x8u)
#define PWM_CONTROL (PWM_BASE + 0xCu)
#define PWM_CONTROL_RUN 0x00010003u

#define INIT_END 0xFF
#define CMD_SLEEP_OUT 0x11
#define CMD_COLUMNS 0x2A
#define CMD_ROWS 0x2B
#define CMD_MEMORY_WRITE 0x2C

enum {
    FIRST_BUS_PIN = 16,
    LAST_BUS_PIN = 25,
    RESET_HIGH_MS = 50,
    RESET_LOW_MS = 150,
    RESET_FIRST_SETTLE_MS = 30,
    RESET_SECOND_SETTLE_MS = 120,
    SLEEP_OUT_MS = 120,
    PWM_GATE = 0x90,
    PWM_RESET = 0x17,
    PWM_RESET_MS = 1,
    PWM_HZ = 10000,
    PWM_FUNCTION = 1,
    FULL_PERCENT = 100,
    GLYPH_COLUMNS = 3,
    GLYPH_ROWS = 5,
    GLYPH_MAX_SCALE = 6,
    GLYPH_BUFFER = (GLYPH_COLUMNS + 1) * GLYPH_MAX_SCALE * GLYPH_ROWS * GLYPH_MAX_SCALE
};

static const Pin BACKLIGHT = {2, 4};
static const Pin RESET = {2, 15};

static const uint8_t INIT_STEPS[] = {
    0x11, 0,
    0x36, 1, 0x00,
    0x3A, 1, 0x05,
    0x21, 0,
    0xB2, 5, 0x05, 0x05, 0x00, 0x33, 0x33,
    0xB7, 1, 0x64,
    0xBB, 1, 0x2A,
    0xC0, 1, 0x2C,
    0xC2, 1, 0x01,
    0xC3, 1, 0x13,
    0xC4, 1, 0x20,
    0xC6, 1, 0x11,
    0xD0, 2, 0xA4, 0xA1,
    0xD6, 1, 0xA1,
    0xE0, 14, 0xD0, 0x06, 0x06, 0x0E, 0x0D, 0x06, 0x2F, 0x3A, 0x47, 0x08, 0x15, 0x14, 0x2C, 0x33,
    0xE1, 14, 0xD0, 0x06, 0x06, 0x0E, 0x0D, 0x06, 0x2F, 0x3B, 0x47, 0x08, 0x15, 0x14, 0x2C, 0x33,
    0x29, 0,
    INIT_END,
};

static const uint8_t GLYPHS[16][GLYPH_ROWS] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7},
    {5, 5, 7, 1, 1}, {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1},
    {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7}, {2, 5, 7, 5, 5}, {6, 5, 6, 5, 6},
    {3, 4, 4, 4, 3}, {6, 5, 5, 5, 6}, {7, 4, 6, 4, 7}, {7, 4, 6, 4, 4},
};

static uint32_t port_idle;
static uint16_t glyph_pixels[GLYPH_BUFFER];

static uint32_t bus_word(uint8_t value, bool is_data)
{
    uint32_t word = (port_idle & ~(LCD_DATA_MASK | LCD_WR | LCD_DC)) |
                    ((uint32_t)value << LCD_DATA_SHIFT);
    return is_data ? word | LCD_DC : word;
}

static void write_strobed(uint32_t word)
{
    volatile uint32_t *port = &REG(GPIO0_BASE + GPIO_DATA);
    *port = word;
    *port = word;
    *port = word | LCD_WR;
}

static void send_command(uint8_t command)
{
    write_strobed(bus_word(command, false));
}

static void send_data(uint8_t value)
{
    write_strobed(bus_word(value, true));
}

static void send_range(uint8_t command, int first, int last)
{
    send_command(command);
    send_data((uint8_t)(first >> 8));
    send_data((uint8_t)first);
    send_data((uint8_t)(last >> 8));
    send_data((uint8_t)last);
}

static void open_window(int x, int y, int width, int height)
{
    send_range(CMD_COLUMNS, x, x + width - 1);
    send_range(CMD_ROWS, y, y + height - 1);
    send_command(CMD_MEMORY_WRITE);
}

static void claim_bus_pins(void)
{
    for (uint8_t pin = FIRST_BUS_PIN; pin <= LAST_BUS_PIN; pin++) {
        gpio_use_as_gpio((Pin){0, pin});
    }
    gpio_use_as_gpio((Pin){0, 15});
    gpio_use_as_gpio((Pin){0, 12});
}

static void make_bus_idle(void)
{
    uint32_t direction = REG(GPIO0_BASE + GPIO_DIRECTION);
    port_idle = (REG(GPIO0_BASE + GPIO_DATA) & ~LCD_BUS_BITS) | LCD_RD;
    REG(GPIO0_BASE + GPIO_DATA) = port_idle | LCD_WR;
    REG(GPIO0_BASE + GPIO_DIRECTION) = direction | LCD_BUS_BITS;
}

static void pulse_reset(uint32_t settle_ms)
{
    gpio_output(RESET, true);
    delay_ms(RESET_HIGH_MS);
    gpio_output(RESET, false);
    delay_ms(RESET_LOW_MS);
    gpio_output(RESET, true);
    delay_ms(settle_ms);
}

static void send_init_sequence(void)
{
    const uint8_t *step = INIT_STEPS;
    while (*step != INIT_END) {
        send_command(step[0]);
        for (uint8_t index = 0; index < step[1]; index++) {
            send_data(step[2 + index]);
        }
        if (step[0] == CMD_SLEEP_OUT) {
            delay_ms(SLEEP_OUT_MS);
        }
        step += 2 + step[1];
    }
}

static void stream_pixel(volatile uint32_t *port, uint32_t high, uint32_t low)
{
    *port = high;
    *port = high;
    *port = high | LCD_WR;
    *port = low;
    *port = low;
    *port = low | LCD_WR;
}

void lcd_init(void)
{
    gpio_output(BACKLIGHT, false);
    claim_bus_pins();
    gpio_output(RESET, true);
    make_bus_idle();
    pulse_reset(RESET_FIRST_SETTLE_MS);
    pulse_reset(RESET_SECOND_SETTLE_MS);
    send_init_sequence();
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, 0);
}

static bool backlight_lit;
static bool pwm_running;
static uint32_t brightness;

static void stop_pwm(void)
{
    if (!pwm_running) {
        return;
    }
    REG(PWM_CONTROL) = 0;
    cru_gate(PWM_GATE, false);
    pwm_running = false;
}

static void run_pwm(uint32_t percent)
{
    if (!pwm_running) {
        cru_gate(PWM_GATE, true);
        cru_reset(PWM_RESET, true);
        delay_ms(PWM_RESET_MS);
        cru_reset(PWM_RESET, false);
        pwm_running = true;
    }
    uint32_t period = timing_pclk_hz() / PWM_HZ;
    REG(PWM_CONTROL) = 0;
    REG(PWM_DUTY) = brightness_inverted_duty(period, percent);
    REG(PWM_COUNTER) = 0;
    REG(PWM_PERIOD) = period;
    REG(PWM_CONTROL) = PWM_CONTROL_RUN;
    gpio_output(BACKLIGHT, true);
    gpio_set_function(BACKLIGHT, PWM_FUNCTION);
}

static void apply_backlight(void)
{
    bool full = brightness == 0 || brightness >= FULL_PERCENT;
    if (backlight_lit && !full) {
        run_pwm(brightness);
        return;
    }
    if (pwm_running) {
        stop_pwm();
        gpio_use_as_gpio(BACKLIGHT);
    }
    gpio_output(BACKLIGHT, backlight_lit);
}

void lcd_backlight(bool on)
{
    backlight_lit = on;
    apply_backlight();
}

void lcd_set_brightness(uint32_t percent)
{
    brightness = percent;
    apply_backlight();
}

void lcd_fill_rect(int x, int y, int width, int height, uint16_t color)
{
    if (width <= 0 || height <= 0) {
        return;
    }
    open_window(x, y, width, height);
    volatile uint32_t *port = &REG(GPIO0_BASE + GPIO_DATA);
    uint32_t high = bus_word((uint8_t)(color >> 8), true);
    uint32_t low = bus_word((uint8_t)color, true);
    for (int count = width * height; count > 0; count--) {
        stream_pixel(port, high, low);
    }
}

void lcd_blit(int x, int y, int width, int height, const uint16_t *pixels)
{
    open_window(x, y, width, height);
    volatile uint32_t *port = &REG(GPIO0_BASE + GPIO_DATA);
    for (int count = width * height; count > 0; count--) {
        uint16_t pixel = *pixels++;
        stream_pixel(port, bus_word((uint8_t)(pixel >> 8), true), bus_word((uint8_t)pixel, true));
    }
}

static void render_glyph(uint32_t nibble, int scale, uint16_t fg, uint16_t bg)
{
    int width = (GLYPH_COLUMNS + 1) * scale;
    for (int row = 0; row < GLYPH_ROWS * scale; row++) {
        uint8_t bits = GLYPHS[nibble][row / scale];
        for (int column = 0; column < width; column++) {
            int cell = column / scale;
            bool lit = cell < GLYPH_COLUMNS && (bits >> (GLYPH_COLUMNS - 1 - cell) & 1u) != 0;
            glyph_pixels[row * width + column] = lit ? fg : bg;
        }
    }
}

void lcd_draw_hex(int x, int y, uint32_t value, int digits, int scale, uint16_t fg, uint16_t bg)
{
    if (scale < 1 || scale > GLYPH_MAX_SCALE) {
        return;
    }
    int width = (GLYPH_COLUMNS + 1) * scale;
    for (int index = 0; index < digits; index++) {
        uint32_t nibble = value >> (4 * (digits - 1 - index)) & 0xFu;
        render_glyph(nibble, scale, fg, bg);
        lcd_blit(x + index * width, y, width, GLYPH_ROWS * scale, glyph_pixels);
    }
}

void lcd_draw_text(int x, int y, const char *text, uint16_t fg, uint16_t bg)
{
    enum { LINE_ROWS = 24 };
    static uint16_t line[LCD_WIDTH * LINE_ROWS];
    int width = gfx_text_width(&FONT_BODY, text);
    width = width < LCD_WIDTH - x ? width : LCD_WIDTH - x;
    if (width <= 0) {
        return;
    }
    Canvas canvas = gfx_canvas(line, width, 0, FONT_BODY.line_height);
    gfx_fill(&canvas, (Rect){0, 0, width, FONT_BODY.line_height}, bg);
    gfx_text(&canvas, &FONT_BODY, 0, 0, text, fg, 0);
    lcd_blit(x, y, width, FONT_BODY.line_height, line);
}
