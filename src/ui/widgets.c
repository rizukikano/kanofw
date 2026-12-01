#include "format.h"

#include "ui.h"

enum {
    CHIP_H = 30,
    CHIP_PAD = 14,
    CARD_TEXT_GAP = 6,
    ROW_ART = 44,
    ROW_H = 54,
    NUMBERED_ROW_H = 48,
    TRACK_TEXT_X = 66,
    NUMBERED_TEXT_X = 46,
    RIGHT_EDGE = SCREEN_W - MARGIN,
    FOCUS_RING = 2,
    FOCUS_OUTSET = 8
};

static Rect to_screen(const Ui *ui, Rect rect, int shelf)
{
    int dx = shelf >= 0 ? ui->view->shelf_x[shelf] : 0;
    return (Rect){rect.x - dx, rect.y - ui->view->scroll_y + ui->viewport.y, rect.w, rect.h};
}

static void grow_content(Ui *ui, Rect rect)
{
    if (rect.y + rect.h > ui->content_height) {
        ui->content_height = rect.y + rect.h;
    }
}

bool ui_item(Ui *ui, Rect rect, int shelf, ItemKind kind, int value, Rect *screen, bool *focused)
{
    int index = ui->count;
    if (index < UI_MAX_ITEMS) {
        ui->items[index] = (Item){{rect.y, (int16_t)rect.x, (int16_t)rect.w, (int16_t)rect.h},
                                  (int8_t)shelf,
                                  (uint8_t)kind,
                                  (int16_t)value};
        ui->count++;
    }
    grow_content(ui, rect);
    *focused = !ui->app->nav_focused && index == ui->view->focus;
    *screen = to_screen(ui, rect, shelf);
    Rect reach = {screen->x - FOCUS_OUTSET, screen->y - FOCUS_OUTSET, screen->w + 2 * FOCUS_OUTSET,
                  screen->h + 2 * FOCUS_OUTSET};
    return ui->canvas != NULL && gfx_visible(ui->canvas, reach);
}

bool ui_deco(Ui *ui, Rect rect, int shelf, Rect *screen)
{
    grow_content(ui, rect);
    *screen = to_screen(ui, rect, shelf);
    return ui->canvas != NULL && gfx_visible(ui->canvas, *screen);
}

static int first_character(const char *text, char *out)
{
    int length = 0;
    if (text[0] != '\0') {
        out[length++] = text[0];
        while (length < 4 && ((unsigned char)text[length] & 0xC0) == 0x80) {
            out[length] = text[length];
            length++;
        }
    }
    return length;
}

void ui_cover(Canvas *canvas, Rect rect, int radius, int album)
{
    const Album info_value = library_album(album);
    const Album *info = &info_value;
    Cover cover;
    if (library_cover(album, rect.w > 110, &cover)) {
        gfx_image_round(canvas, rect, radius, cover.pixels, cover.side);
        return;
    }
    gfx_round_gradient(canvas, rect, radius, info->cover_top, info->cover_bottom);
    const Font *font = rect.w >= 90 ? &FONT_DISPLAY : rect.w >= 40 ? &FONT_TITLE : NULL;
    if (font == NULL) {
        return;
    }
    char initial[5];
    initial[first_character(info->title, initial)] = '\0';
    uint16_t ink = gfx_blend(COLOR_TEXT, info->cover_bottom, 150);
    int inset = rect.w / 10;
    gfx_text(canvas, font, rect.x + inset, rect.y + rect.h - inset - font->line_height, initial,
             ink, 0);
}

static int first_album_of(int artist)
{
    for (int album = 0; album < library_album_count(); album++) {
        if (library_album(album).artist == artist) {
            return album;
        }
    }
    return 0;
}

static void initials(const char *name, char *out)
{
    int length = 0;
    int taken = 0;
    bool word_start = true;
    while (*name != '\0' && taken < 2) {
        int bytes = first_character(name, out + length);
        if (word_start && *name != ' ') {
            length += bytes;
            taken++;
        }
        word_start = *name == ' ';
        name += bytes;
    }
    out[length] = '\0';
}

void ui_avatar(Canvas *canvas, int center_x, int center_y, int radius, int artist)
{
    const Album album_value = library_album(first_album_of(artist));
    const Album *album = &album_value;
    Rect rect = {center_x - radius, center_y - radius, radius * 2, radius * 2};
    gfx_round_gradient(canvas, rect, radius, album->cover_top, album->cover_bottom);
    char letters[9];
    initials(library_artist(artist), letters);
    const Font *font = radius >= 30 ? &FONT_DISPLAY : &FONT_TITLE;
    gfx_text_centered(canvas, font, center_x, center_y - font->line_height / 2, letters,
                      COLOR_TEXT, 0);
}

void ui_section(Ui *ui, int y, const char *title)
{
    Rect screen;
    if (ui_deco(ui, (Rect){MARGIN, y, SCREEN_W - 2 * MARGIN, FONT_HEADING.line_height}, -1,
                &screen)) {
        gfx_text(ui->canvas, &FONT_HEADING, screen.x, screen.y, title, COLOR_TEXT, screen.w);
    }
}

int ui_chip(Ui *ui, int x, int y, const char *label, bool selected, int action)
{
    int width = gfx_text_width(&FONT_LABEL, label) + 2 * CHIP_PAD;
    Rect screen;
    bool focused;
    if (ui_item(ui, (Rect){x, y, width, CHIP_H}, 0, ITEM_ACTION, action, &screen, &focused)) {
        bool light = selected || focused;
        gfx_round_rect(ui->canvas, screen, 8, light ? COLOR_TEXT : COLOR_CHIP);
        if (focused && selected) {
            gfx_round_frame(ui->canvas, screen, 8, FOCUS_RING, COLOR_ACCENT);
        }
        gfx_text(ui->canvas, &FONT_LABEL, screen.x + CHIP_PAD,
                 screen.y + (CHIP_H - FONT_LABEL.line_height) / 2, label,
                 light ? COLOR_BLACK : COLOR_TEXT, 0);
    }
    return width;
}

static void focus_ring(Canvas *canvas, Rect rect, int radius)
{
    Rect ring = {rect.x - 4, rect.y - 4, rect.w + 8, rect.h + 8};
    gfx_round_frame(canvas, ring, radius + 4, FOCUS_RING + 1, COLOR_TEXT);
}

void ui_album_card(Ui *ui, int x, int y, int size, int album, int shelf)
{
    int height = size + CARD_TEXT_GAP + FONT_LABEL.line_height + FONT_SMALL.line_height;
    Rect screen;
    bool focused;
    if (!ui_item(ui, (Rect){x, y, size, height}, shelf, ITEM_ALBUM, album, &screen, &focused)) {
        return;
    }
    Rect art = {screen.x, screen.y, size, size};
    ui_cover(ui->canvas, art, 6, album);
    if (focused) {
        focus_ring(ui->canvas, art, 6);
    }
    if (app_album_liked(ui->app, album)) {
        gfx_circle(ui->canvas, art.x + size - 14, art.y + 14, 11, COLOR_BLACK);
        gfx_icon_centered(ui->canvas, &ICON_FAVORITE_16, art.x + size - 14, art.y + 14,
                          COLOR_ACCENT);
    }
    const Album info_value = library_album(album);
    const Album *info = &info_value;
    int text_y = screen.y + size + CARD_TEXT_GAP;
    gfx_text(ui->canvas, &FONT_LABEL, screen.x, text_y, info->title, COLOR_TEXT, size);
    gfx_text(ui->canvas, &FONT_SMALL, screen.x, text_y + FONT_LABEL.line_height,
             library_artist(info->artist), COLOR_TEXT_2, size);
}

void ui_artist_card(Ui *ui, int x, int y, int artist, int shelf)
{
    enum { DIAMETER = 84 };
    Rect screen;
    bool focused;
    Rect rect = {x, y, DIAMETER, DIAMETER + CARD_TEXT_GAP + FONT_LABEL.line_height};
    if (!ui_item(ui, rect, shelf, ITEM_ARTIST, artist, &screen, &focused)) {
        return;
    }
    int center_x = screen.x + DIAMETER / 2;
    ui_avatar(ui->canvas, center_x, screen.y + DIAMETER / 2, DIAMETER / 2, artist);
    if (focused) {
        focus_ring(ui->canvas, (Rect){screen.x, screen.y, DIAMETER, DIAMETER}, DIAMETER / 2);
    }
    gfx_text_centered(ui->canvas, &FONT_LABEL, center_x, screen.y + DIAMETER + CARD_TEXT_GAP,
                      library_artist(artist), COLOR_TEXT, DIAMETER + 8);
}

void format_time(char *out, uint32_t seconds)
{
    text_format(out, 8, "%u:%02u", (unsigned)(seconds / 60 % 100), (unsigned)(seconds % 60));
}

static void row_leading(Ui *ui, Rect screen, int list_index, int track, bool numbered)
{
    bool current = app_current_track(ui->app) == track;
    if (!numbered) {
        Rect art = {screen.x + 8, screen.y + (ROW_H - ROW_ART) / 2, ROW_ART, ROW_ART};
        ui_cover(ui->canvas, art, 4, library_track(track).album);
        if (current) {
            gfx_round_rect(ui->canvas, art, 4, gfx_blend(COLOR_BLACK, COLOR_TEXT, 110));
            gfx_icon_centered(ui->canvas, &ICON_GRAPHIC_EQ_18, art.x + ROW_ART / 2,
                              art.y + ROW_ART / 2, COLOR_TEXT);
        }
        return;
    }
    int center_y = screen.y + NUMBERED_ROW_H / 2;
    if (current) {
        gfx_icon_centered(ui->canvas, &ICON_GRAPHIC_EQ_18, screen.x + 22, center_y, COLOR_ACCENT);
        return;
    }
    char number[6];
    text_format(number, sizeof number, "%d", list_index + 1);
    gfx_text_centered(ui->canvas, &FONT_BODY, screen.x + 22, center_y - FONT_BODY.line_height / 2,
                      number, COLOR_TEXT_2, 0);
}

void ui_track_row(Ui *ui, int y, int list_index, int track, bool numbered)
{
    int height = numbered ? NUMBERED_ROW_H : ROW_H;
    Rect screen;
    bool focused;
    Rect rect = {4, y, SCREEN_W - 8, height};
    if (!ui_item(ui, rect, -1, ITEM_TRACK, list_index, &screen, &focused)) {
        return;
    }
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 8, COLOR_ROW_FOCUS);
    }
    row_leading(ui, screen, list_index, track, numbered);
    const Track info_value = library_track(track);
    const Track *info = &info_value;
    const Album album_value = library_album(info->album);
    const Album *album = &album_value;
    char duration[8];
    format_time(duration, info->seconds);
    int right = RIGHT_EDGE - 4;
    gfx_text_right(ui->canvas, &FONT_SMALL, right, screen.y + (height - FONT_SMALL.line_height) / 2,
                   duration, COLOR_TEXT_2);
    int text_x = screen.x + (numbered ? NUMBERED_TEXT_X : TRACK_TEXT_X) - 4;
    int text_width = right - 34 - text_x;
    if (app_is_liked(ui->app, track)) {
        gfx_icon_centered(ui->canvas, &ICON_FAVORITE_16, right - 42, screen.y + height / 2,
                          COLOR_TEXT_2);
        text_width -= 18;
    }
    int title_y = screen.y + (height - FONT_TITLE.line_height - FONT_SMALL.line_height) / 2;
    gfx_text(ui->canvas, &FONT_TITLE, text_x, title_y, library_track_title(track), COLOR_TEXT,
             text_width);
    char subtitle[64];
    text_format(subtitle, sizeof subtitle, numbered ? "%s" : "%s \xE2\x80\xA2 %s",
             library_artist(album->artist), album->title);
    gfx_text(ui->canvas, &FONT_SMALL, text_x, title_y + FONT_TITLE.line_height, subtitle,
             COLOR_TEXT_2, text_width);
}

void ui_pill(Ui *ui, Rect rect, const char *label, const Icon *icon, bool primary, int action)
{
    Rect screen;
    bool focused;
    if (!ui_item(ui, rect, -1, ITEM_ACTION, action, &screen, &focused)) {
        return;
    }
    uint16_t fill = primary ? COLOR_TEXT : COLOR_CHIP;
    uint16_t ink = primary ? COLOR_BLACK : COLOR_TEXT;
    gfx_round_rect(ui->canvas, screen, rect.h / 2, fill);
    if (focused) {
        focus_ring(ui->canvas, screen, rect.h / 2);
    }
    int text_width = gfx_text_width(&FONT_LABEL, label);
    int content = text_width + (icon != NULL ? icon->size + 6 : 0);
    int x = screen.x + (rect.w - content) / 2;
    if (icon != NULL) {
        gfx_icon(ui->canvas, icon, x, screen.y + (rect.h - icon->size) / 2, ink);
        x += icon->size + 6;
    }
    gfx_text(ui->canvas, &FONT_LABEL, x, screen.y + (rect.h - FONT_LABEL.line_height) / 2, label,
             ink, 0);
}

void ui_tile(Ui *ui, Rect rect, const char *label, uint16_t stripe, ItemKind kind, int value)
{
    Rect screen;
    bool focused;
    if (!ui_item(ui, rect, -1, kind, value, &screen, &focused)) {
        return;
    }
    gfx_round_rect(ui->canvas, screen, 6, focused ? COLOR_SURFACE_HIGH : COLOR_SURFACE);
    gfx_fill(ui->canvas, (Rect){screen.x, screen.y + 6, 5, rect.h - 12}, stripe);
    if (focused) {
        focus_ring(ui->canvas, screen, 6);
    }
    gfx_text(ui->canvas, &FONT_TITLE, screen.x + 16, screen.y + (rect.h - FONT_TITLE.line_height) / 2,
             label, COLOR_TEXT, rect.w - 22);
}

void ui_empty(Ui *ui, int y, const char *title, const char *hint)
{
    Rect screen;
    Rect rect = {MARGIN, y, SCREEN_W - 2 * MARGIN, 60};
    if (!ui_deco(ui, rect, -1, &screen)) {
        return;
    }
    gfx_text_centered(ui->canvas, &FONT_TITLE, SCREEN_W / 2, screen.y + 8, title, COLOR_TEXT,
                      rect.w);
    gfx_text_centered(ui->canvas, &FONT_SMALL, SCREEN_W / 2, screen.y + 32, hint, COLOR_TEXT_2,
                      rect.w);
}

typedef struct Accent {
    const char *name;
    uint16_t color;
} Accent;

static const Accent ACCENTS[ACCENT_CHOICES] = {
    {"Red", RGB565(0xFF, 0x00, 0x00)},    {"Orange", RGB565(0xE6, 0x4A, 0x19)},
    {"Green", RGB565(0x2E, 0x9E, 0x4F)},  {"Teal", RGB565(0x00, 0x89, 0x7B)},
    {"Blue", RGB565(0x29, 0x79, 0xFF)},   {"Purple", RGB565(0x9C, 0x4D, 0xFF)},
    {"Pink", RGB565(0xE9, 0x1E, 0x63)},
};

static uint8_t accent_choice;

uint16_t ui_accent(void)
{
    return ACCENTS[accent_choice].color;
}

void ui_set_accent(int choice)
{
    accent_choice = (uint8_t)(choice >= 0 && choice < ACCENT_CHOICES ? choice : 0);
}

const char *ui_accent_name(int choice)
{
    return ACCENTS[choice >= 0 && choice < ACCENT_CHOICES ? choice : 0].name;
}
