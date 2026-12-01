#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    LCD_WIDTH = 240,
    LCD_HEIGHT = 320
};

void lcd_init(void);
void lcd_backlight(bool on);
void lcd_set_brightness(uint32_t percent);
void lcd_fill_rect(int x, int y, int width, int height, uint16_t color);
void lcd_blit(int x, int y, int width, int height, const uint16_t *pixels);
void lcd_draw_text(int x, int y, const char *text, uint16_t fg, uint16_t bg);
void lcd_draw_hex(int x, int y, uint32_t value, int digits, int scale, uint16_t fg, uint16_t bg);
