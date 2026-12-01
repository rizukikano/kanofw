#include "gfx.h"

#include <stddef.h>

#define SPREAD_MASK 0x07E0F81Fu
#define SUBSAMPLES 4
#define FULL_COVERAGE (SUBSAMPLES * SUBSAMPLES)
#define REPLACEMENT_CHARACTER '?'
#define ELLIPSIS 0x2026u

typedef struct Span {
    int x0;
    int x1;
    int y0;
    int y1;
} Span;

uint16_t gfx_blend(uint16_t foreground, uint16_t background, uint32_t alpha)
{
    uint32_t weight = (alpha + 4) >> 3;
    uint32_t fg = (foreground | (uint32_t)foreground << 16) & SPREAD_MASK;
    uint32_t bg = (background | (uint32_t)background << 16) & SPREAD_MASK;
    uint32_t mixed = ((fg * weight + bg * (32 - weight)) >> 5) & SPREAD_MASK;
    return (uint16_t)(mixed | mixed >> 16);
}

uint16_t gfx_mix(uint16_t from, uint16_t to, int step, int steps)
{
    if (steps <= 0) {
        return to;
    }
    return gfx_blend(to, from, (uint32_t)(step * 255 / steps));
}

Canvas gfx_canvas(uint16_t *pixels, int width, int top, int height)
{
    Canvas canvas = {pixels, width, top, height, {0, 0, 0, 0}};
    gfx_reset_clip(&canvas);
    return canvas;
}

void gfx_reset_clip(Canvas *canvas)
{
    canvas->clip = (Rect){0, canvas->top, canvas->width, canvas->height};
}

static int max_int(int a, int b)
{
    return a > b ? a : b;
}

static int min_int(int a, int b)
{
    return a < b ? a : b;
}

void gfx_set_clip(Canvas *canvas, Rect clip)
{
    int x0 = max_int(clip.x, 0);
    int y0 = max_int(clip.y, canvas->top);
    int x1 = min_int(clip.x + clip.w, canvas->width);
    int y1 = min_int(clip.y + clip.h, canvas->top + canvas->height);
    canvas->clip = (Rect){x0, y0, max_int(x1 - x0, 0), max_int(y1 - y0, 0)};
}

static Span clip_span(const Canvas *canvas, Rect rect)
{
    Rect clip = canvas->clip;
    return (Span){max_int(rect.x, clip.x), min_int(rect.x + rect.w, clip.x + clip.w),
                  max_int(rect.y, clip.y), min_int(rect.y + rect.h, clip.y + clip.h)};
}

bool gfx_visible(const Canvas *canvas, Rect rect)
{
    Span span = clip_span(canvas, rect);
    return span.x0 < span.x1 && span.y0 < span.y1;
}

static uint16_t *pixel_at(Canvas *canvas, int x, int y)
{
    return canvas->pixels + (size_t)(y - canvas->top) * (size_t)canvas->width + (size_t)x;
}

void gfx_fill(Canvas *canvas, Rect rect, uint16_t color)
{
    Span span = clip_span(canvas, rect);
    for (int y = span.y0; y < span.y1; y++) {
        uint16_t *row = pixel_at(canvas, 0, y);
        for (int x = span.x0; x < span.x1; x++) {
            row[x] = color;
        }
    }
}

static uint16_t gradient_at(Rect rect, int y, uint16_t top, uint16_t bottom)
{
    return gfx_mix(top, bottom, y - rect.y, rect.h > 1 ? rect.h - 1 : 1);
}

void gfx_gradient(Canvas *canvas, Rect rect, uint16_t top, uint16_t bottom)
{
    Span span = clip_span(canvas, rect);
    for (int y = span.y0; y < span.y1; y++) {
        uint16_t color = gradient_at(rect, y, top, bottom);
        uint16_t *row = pixel_at(canvas, 0, y);
        for (int x = span.x0; x < span.x1; x++) {
            row[x] = color;
        }
    }
}

static int corner_offset(int position, int start, int length, int radius)
{
    if (position < start + radius) {
        return start + radius - position;
    }
    if (position >= start + length - radius) {
        return position - (start + length - radius - 1);
    }
    return 0;
}

static int corner_coverage(int dx, int dy, int radius)
{
    int count = 0;
    int limit = radius * radius * SUBSAMPLES * SUBSAMPLES * 4;
    for (int sy = 0; sy < SUBSAMPLES; sy++) {
        int py = (dy * SUBSAMPLES - sy) * 2 - 1;
        for (int sx = 0; sx < SUBSAMPLES; sx++) {
            int px = (dx * SUBSAMPLES - sx) * 2 - 1;
            int ox = px > 0 ? px : 0;
            int oy = py > 0 ? py : 0;
            count += ox * ox + oy * oy <= limit ? 1 : 0;
        }
    }
    return count;
}

static int round_rect_coverage(Rect rect, int radius, int x, int y)
{
    if (x < rect.x || x >= rect.x + rect.w || y < rect.y || y >= rect.y + rect.h) {
        return 0;
    }
    int dx = corner_offset(x, rect.x, rect.w, radius);
    int dy = corner_offset(y, rect.y, rect.h, radius);
    if (dx == 0 || dy == 0) {
        return FULL_COVERAGE;
    }
    return corner_coverage(dx, dy, radius);
}

static int clamp_radius(Rect rect, int radius)
{
    int limit = min_int(rect.w, rect.h) / 2;
    return radius < 0 ? 0 : min_int(radius, limit);
}

static void paint_coverage(uint16_t *pixel, uint16_t color, int coverage)
{
    if (coverage >= FULL_COVERAGE) {
        *pixel = color;
    } else if (coverage > 0) {
        *pixel = gfx_blend(color, *pixel, (uint32_t)(coverage * 255 / FULL_COVERAGE));
    }
}

void gfx_round_gradient(Canvas *canvas, Rect rect, int radius, uint16_t top, uint16_t bottom)
{
    radius = clamp_radius(rect, radius);
    Span span = clip_span(canvas, rect);
    for (int y = span.y0; y < span.y1; y++) {
        uint16_t color = gradient_at(rect, y, top, bottom);
        uint16_t *row = pixel_at(canvas, 0, y);
        bool straight = y >= rect.y + radius && y < rect.y + rect.h - radius;
        for (int x = span.x0; x < span.x1; x++) {
            if (straight) {
                row[x] = color;
            } else {
                paint_coverage(&row[x], color, round_rect_coverage(rect, radius, x, y));
            }
        }
    }
}

void gfx_round_rect(Canvas *canvas, Rect rect, int radius, uint16_t color)
{
    gfx_round_gradient(canvas, rect, radius, color, color);
}

void gfx_round_frame(Canvas *canvas, Rect rect, int radius, int thickness, uint16_t color)
{
    radius = clamp_radius(rect, radius);
    Rect inner = {rect.x + thickness, rect.y + thickness, rect.w - 2 * thickness,
                  rect.h - 2 * thickness};
    int inner_radius = clamp_radius(inner, radius - thickness);
    Span span = clip_span(canvas, rect);
    for (int y = span.y0; y < span.y1; y++) {
        uint16_t *row = pixel_at(canvas, 0, y);
        for (int x = span.x0; x < span.x1; x++) {
            int coverage = round_rect_coverage(rect, radius, x, y) -
                           round_rect_coverage(inner, inner_radius, x, y);
            paint_coverage(&row[x], color, coverage);
        }
    }
}

static uint16_t mix565(uint16_t a, uint16_t b, uint32_t weight)
{
    uint32_t first = (a | (uint32_t)a << 16) & SPREAD_MASK;
    uint32_t second = (b | (uint32_t)b << 16) & SPREAD_MASK;
    uint32_t mixed = ((first * (32 - weight) + second * weight) >> 5) & SPREAD_MASK;
    return (uint16_t)(mixed | mixed >> 16);
}

static int sample_position(int offset, int length, int side)
{
    int position = ((2 * offset + 1) * side * 128) / length - 128;
    int last = (side - 1) * 256;
    return position < 0 ? 0 : position > last ? last : position;
}

static uint16_t sample_image(const uint16_t *pixels, int side, int u, int v)
{
    int x0 = u >> 8;
    int y0 = v >> 8;
    int x1 = x0 + 1 < side ? x0 + 1 : x0;
    int y1 = y0 + 1 < side ? y0 + 1 : y0;
    uint32_t wx = (uint32_t)(u & 255) >> 3;
    uint32_t wy = (uint32_t)(v & 255) >> 3;
    uint16_t top = mix565(pixels[y0 * side + x0], pixels[y0 * side + x1], wx);
    uint16_t bottom = mix565(pixels[y1 * side + x0], pixels[y1 * side + x1], wx);
    return mix565(top, bottom, wy);
}

void gfx_image_round(Canvas *canvas, Rect rect, int radius, const uint16_t *pixels, int side)
{
    radius = clamp_radius(rect, radius);
    Span span = clip_span(canvas, rect);
    bool smooth = rect.w > side;
    for (int y = span.y0; y < span.y1; y++) {
        uint16_t *row = pixel_at(canvas, 0, y);
        bool straight = y >= rect.y + radius && y < rect.y + rect.h - radius;
        int v = sample_position(y - rect.y, rect.h, side);
        for (int x = span.x0; x < span.x1; x++) {
            int u = sample_position(x - rect.x, rect.w, side);
            uint16_t color = smooth ? sample_image(pixels, side, u, v)
                                    : pixels[((v + 128) >> 8) * side + ((u + 128) >> 8)];
            if (straight) {
                row[x] = color;
            } else {
                paint_coverage(&row[x], color, round_rect_coverage(rect, radius, x, y));
            }
        }
    }
}

void gfx_circle(Canvas *canvas, int center_x, int center_y, int radius, uint16_t color)
{
    gfx_round_rect(canvas, (Rect){center_x - radius, center_y - radius, 2 * radius, 2 * radius},
                   radius, color);
}

static void paint_mask(Canvas *canvas, Rect rect, const uint8_t *mask, uint16_t color)
{
    Span span = clip_span(canvas, rect);
    for (int y = span.y0; y < span.y1; y++) {
        uint16_t *row = pixel_at(canvas, 0, y);
        int base = (y - rect.y) * rect.w;
        for (int x = span.x0; x < span.x1; x++) {
            int index = base + x - rect.x;
            uint32_t level = (uint32_t)(index & 1 ? mask[index >> 1] & 0xF : mask[index >> 1] >> 4);
            if (level == 15) {
                row[x] = color;
            } else if (level != 0) {
                row[x] = gfx_blend(color, row[x], level * 17);
            }
        }
    }
}

void gfx_icon(Canvas *canvas, const Icon *icon, int x, int y, uint16_t color)
{
    paint_mask(canvas, (Rect){x + icon->x, y + icon->y, icon->width, icon->height}, icon->mask,
               color);
}

void gfx_icon_centered(Canvas *canvas, const Icon *icon, int center_x, int center_y,
                       uint16_t color)
{
    gfx_icon(canvas, icon, center_x - icon->size / 2, center_y - icon->size / 2, color);
}

static uint32_t continuation(const char **text, uint32_t value, int count)
{
    for (int index = 0; index < count; index++) {
        unsigned char byte = (unsigned char)**text;
        if ((byte & 0xC0) != 0x80) {
            return REPLACEMENT_CHARACTER;
        }
        value = value << 6 | (byte & 0x3F);
        (*text)++;
    }
    return value;
}

static uint32_t next_codepoint(const char **text)
{
    unsigned char lead = (unsigned char)**text;
    (*text)++;
    if (lead < 0x80) {
        return lead;
    }
    if ((lead & 0xE0) == 0xC0) {
        return continuation(text, lead & 0x1Fu, 1);
    }
    if ((lead & 0xF0) == 0xE0) {
        return continuation(text, lead & 0x0Fu, 2);
    }
    if ((lead & 0xF8) == 0xF0) {
        return continuation(text, lead & 0x07u, 3);
    }
    return REPLACEMENT_CHARACTER;
}

typedef struct Glyph {
    const uint8_t *mask;
    int width;
    int height;
    int x;
    int y;
    int advance;
} Glyph;

enum {
    LINE_OVERHANG = 4
};

static GfxGlyphSource extra_source;
static void *extra_context;

void gfx_set_glyph_source(GfxGlyphSource source, void *context)
{
    extra_source = source;
    extra_context = context;
}

static int builtin_index(uint32_t codepoint)
{
    if (codepoint >= 32 && codepoint <= 126) {
        return (int)codepoint - 32;
    }
    if (codepoint >= 160 && codepoint <= 255) {
        return 95 + (int)codepoint - 160;
    }
    int extras = (int)(sizeof FONT_EXTRA_CODEPOINTS / sizeof FONT_EXTRA_CODEPOINTS[0]);
    for (int index = 0; index < extras; index++) {
        if (FONT_EXTRA_CODEPOINTS[index] == codepoint) {
            return 95 + 96 + index;
        }
    }
    return -1;
}

static Glyph find_glyph(const Font *font, uint32_t codepoint)
{
    int index = builtin_index(codepoint);
    GfxExtraGlyph extra;
    if (index < 0 && extra_source != NULL && extra_source(extra_context, codepoint, &extra)) {
        return (Glyph){extra.mask, extra.width, extra.height, 0, font->ascent - extra.baseline,
                       extra.advance};
    }
    const FontGlyph *glyph = &font->glyphs[index >= 0 ? index : REPLACEMENT_CHARACTER - 32];
    return (Glyph){font->bitmaps + glyph->offset, glyph->width, glyph->height, glyph->x,
                   font->ascent + glyph->y, glyph->advance};
}

int gfx_text_width(const Font *font, const char *text)
{
    int width = 0;
    while (*text != '\0') {
        width += find_glyph(font, next_codepoint(&text)).advance;
    }
    return width;
}

static int draw_glyph(Canvas *canvas, const Glyph *glyph, int x, int y, uint16_t color)
{
    Rect rect = {x + glyph->x, y + glyph->y, glyph->width, glyph->height};
    if (glyph->width > 0 && gfx_visible(canvas, rect)) {
        paint_mask(canvas, rect, glyph->mask, color);
    }
    return glyph->advance;
}

int gfx_text(Canvas *canvas, const Font *font, int x, int y, const char *text, uint16_t color,
             int max_width)
{
    Rect line = {x, y - LINE_OVERHANG, max_width > 0 ? max_width : canvas->width,
                 font->line_height + 2 * LINE_OVERHANG};
    if (!gfx_visible(canvas, line)) {
        return 0;
    }
    bool whole = max_width <= 0 || gfx_text_width(font, text) <= max_width;
    int limit = whole ? max_width : max_width - find_glyph(font, ELLIPSIS).advance;
    int pen = x;
    while (*text != '\0') {
        Glyph glyph = find_glyph(font, next_codepoint(&text));
        if (!whole && pen + glyph.advance - x > limit) {
            break;
        }
        pen += draw_glyph(canvas, &glyph, pen, y, color);
    }
    if (!whole) {
        Glyph ellipsis = find_glyph(font, ELLIPSIS);
        pen += draw_glyph(canvas, &ellipsis, pen, y, color);
    }
    return pen - x;
}

void gfx_text_centered(Canvas *canvas, const Font *font, int center_x, int y, const char *text,
                       uint16_t color, int max_width)
{
    int width = gfx_text_width(font, text);
    if (max_width > 0 && width > max_width) {
        width = max_width;
    }
    gfx_text(canvas, font, center_x - width / 2, y, text, color, max_width);
}

void gfx_text_right(Canvas *canvas, const Font *font, int right, int y, const char *text,
                    uint16_t color)
{
    gfx_text(canvas, font, right - gfx_text_width(font, text), y, text, color, 0);
}
