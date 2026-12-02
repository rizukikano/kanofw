#pragma once

#include <stdint.h>

enum {
    FONT_CODEPOINT_COUNT = 199
};

typedef struct FontGlyph {
    uint16_t offset;
    uint8_t width;
    uint8_t height;
    int8_t x;
    int8_t y;
    uint8_t advance;
} FontGlyph;

typedef struct Font {
    const FontGlyph *glyphs;
    const uint8_t *bitmaps;
    uint8_t ascent;
    uint8_t descent;
    uint8_t line_height;
} Font;

typedef struct Icon {
    uint8_t size;
    uint8_t width;
    uint8_t height;
    int8_t x;
    int8_t y;
    const uint8_t *mask;
} Icon;

static const uint16_t FONT_EXTRA_CODEPOINTS[8] = {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026};

extern const Font FONT_SMALL;
extern const Font FONT_BODY;
extern const Font FONT_LABEL;
extern const Font FONT_TITLE;
extern const Font FONT_HEADING;
extern const Font FONT_DISPLAY;

extern const Icon ICON_HOME_24;
extern const Icon ICON_EXPLORE_24;
extern const Icon ICON_LIBRARY_MUSIC_24;
extern const Icon ICON_PLAY_ARROW_16;
extern const Icon ICON_PLAY_ARROW_28;
extern const Icon ICON_PLAY_ARROW_32;
extern const Icon ICON_PAUSE_28;
extern const Icon ICON_PAUSE_32;
extern const Icon ICON_SKIP_NEXT_28;
extern const Icon ICON_SKIP_NEXT_32;
extern const Icon ICON_SKIP_PREVIOUS_32;
extern const Icon ICON_SHUFFLE_16;
extern const Icon ICON_SHUFFLE_24;
extern const Icon ICON_REPEAT_24;
extern const Icon ICON_REPEAT_ONE_24;
extern const Icon ICON_EXPAND_MORE_28;
extern const Icon ICON_ARROW_BACK_24;
extern const Icon ICON_FAVORITE_16;
extern const Icon ICON_FAVORITE_24;
extern const Icon ICON_FAVORITE_BORDER_24;
extern const Icon ICON_MUSIC_NOTE_16;
extern const Icon ICON_GRAPHIC_EQ_18;
extern const Icon ICON_VOLUME_UP_20;
extern const Icon ICON_HISTORY_24;
extern const Icon ICON_SETTINGS_24;
extern const Icon ICON_LOCK_24;
extern const Icon ICON_LOCK_16;
extern const Icon ICON_VOLUME_UP_16;
extern const Icon ICON_BLUETOOTH_16;
extern const Icon ICON_QUEUE_MUSIC_24;
