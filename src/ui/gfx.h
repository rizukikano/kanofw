#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "fonts.h"

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))

typedef struct Rect {
    int x;
    int y;
    int w;
    int h;
} Rect;

typedef struct Canvas {
    uint16_t *pixels;
    int width;
    int top;
    int height;
    Rect clip;
} Canvas;

uint16_t gfx_blend(uint16_t foreground, uint16_t background, uint32_t alpha);
uint16_t gfx_mix(uint16_t from, uint16_t to, int step, int steps);

Canvas gfx_canvas(uint16_t *pixels, int width, int top, int height);
void gfx_set_clip(Canvas *canvas, Rect clip);
void gfx_reset_clip(Canvas *canvas);
bool gfx_visible(const Canvas *canvas, Rect rect);

void gfx_fill(Canvas *canvas, Rect rect, uint16_t color);
void gfx_gradient(Canvas *canvas, Rect rect, uint16_t top, uint16_t bottom);
void gfx_round_rect(Canvas *canvas, Rect rect, int radius, uint16_t color);
void gfx_round_gradient(Canvas *canvas, Rect rect, int radius, uint16_t top, uint16_t bottom);
void gfx_round_frame(Canvas *canvas, Rect rect, int radius, int thickness, uint16_t color);
void gfx_circle(Canvas *canvas, int center_x, int center_y, int radius, uint16_t color);
void gfx_icon(Canvas *canvas, const Icon *icon, int x, int y, uint16_t color);
void gfx_icon_centered(Canvas *canvas, const Icon *icon, int center_x, int center_y,
                       uint16_t color);

void gfx_image_round(Canvas *canvas, Rect rect, int radius, const uint16_t *pixels, int side);

typedef struct GfxExtraGlyph {
    const uint8_t *mask;
    uint8_t width;
    uint8_t height;
    uint8_t advance;
    uint8_t baseline;
} GfxExtraGlyph;

typedef bool (*GfxGlyphSource)(void *context, uint32_t codepoint, GfxExtraGlyph *glyph);

void gfx_set_glyph_source(GfxGlyphSource source, void *context);
int gfx_text_width(const Font *font, const char *text);
int gfx_text(Canvas *canvas, const Font *font, int x, int y, const char *text, uint16_t color,
             int max_width);
void gfx_text_centered(Canvas *canvas, const Font *font, int center_x, int y, const char *text,
                       uint16_t color, int max_width);
void gfx_text_right(Canvas *canvas, const Font *font, int right, int y, const char *text,
                    uint16_t color);
