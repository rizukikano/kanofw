#include "format.h"

#include "ui.h"

enum {
    ROW_H = 48,
    TEXT_X = 16,
    NUMBERED_TEXT_X = 46,
    RIGHT_EDGE = SCREEN_W - MARGIN,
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
    gfx_round_rect(canvas, rect, radius, info->color);
    const Font *font = rect.w >= 90 ? &FONT_DISPLAY : rect.w >= 40 ? &FONT_TITLE : NULL;
    if (font == NULL) {
        return;
    }
    char initial[5];
    initial[first_character(info->title, initial)] = '\0';
    uint16_t ink = gfx_blend(COLOR_TEXT, info->color, 150);
    int inset = rect.w / 10;
    gfx_text(canvas, font, rect.x + inset, rect.y + rect.h - inset - font->line_height, initial,
             ink, 0);
}

void ui_section(Ui *ui, int y, const char *title)
{
    Rect screen;
    if (ui_deco(ui, (Rect){MARGIN, y, SCREEN_W - 2 * MARGIN, FONT_HEADING.line_height}, -1,
                &screen)) {
        gfx_text(ui->canvas, &FONT_HEADING, screen.x, screen.y, title, COLOR_TEXT, screen.w);
    }
}

void format_time(char *out, uint32_t seconds)
{
    text_format(out, 8, "%u:%02u", (unsigned)(seconds / 60 % 100), (unsigned)(seconds % 60));
}

void ui_text_row(Ui *ui, int y, ItemKind kind, int value, const char *title, const char *detail)
{
    Rect screen;
    bool focused;
    if (!ui_item(ui, (Rect){4, y, SCREEN_W - 8, ROW_H}, -1, kind, value, &screen, &focused)) {
        return;
    }
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 8, COLOR_ROW_FOCUS);
    }
    int width = RIGHT_EDGE - 4 - TEXT_X;
    if (detail == NULL) {
        gfx_text(ui->canvas, &FONT_TITLE, TEXT_X, screen.y + (ROW_H - FONT_TITLE.line_height) / 2,
                 title, COLOR_TEXT, width);
        return;
    }
    int title_y = screen.y + (ROW_H - FONT_TITLE.line_height - FONT_SMALL.line_height) / 2;
    gfx_text(ui->canvas, &FONT_TITLE, TEXT_X, title_y, title, COLOR_TEXT, width);
    gfx_text(ui->canvas, &FONT_SMALL, TEXT_X, title_y + FONT_TITLE.line_height, detail,
             COLOR_TEXT_2, width);
}

void ui_track_row(Ui *ui, int y, int list_index, int track, bool numbered)
{
    Rect screen;
    bool focused;
    if (!ui_item(ui, (Rect){4, y, SCREEN_W - 8, ROW_H}, -1, ITEM_TRACK, list_index, &screen,
                 &focused)) {
        return;
    }
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 8, COLOR_ROW_FOCUS);
    }
    bool current = app_current_track(ui->app) == track;
    int text_x = numbered ? NUMBERED_TEXT_X : TEXT_X;
    if (numbered) {
        char number[6];
        text_format(number, sizeof number, "%d", list_index + 1);
        gfx_text_centered(ui->canvas, &FONT_BODY, screen.x + 22,
                          screen.y + (ROW_H - FONT_BODY.line_height) / 2, number,
                          current ? COLOR_ACCENT : COLOR_TEXT_2, 0);
    }
    const Track info = library_track(track);
    const Album album = library_album(info.album);
    char duration[8];
    format_time(duration, info.seconds);
    int right = RIGHT_EDGE - 4;
    gfx_text_right(ui->canvas, &FONT_SMALL, right, screen.y + (ROW_H - FONT_SMALL.line_height) / 2,
                   duration, COLOR_TEXT_2);
    int text_width = right - 34 - text_x;
    if (app_is_liked(ui->app, track)) {
        gfx_icon_centered(ui->canvas, &ICON_FAVORITE_16, right - 42, screen.y + ROW_H / 2,
                          COLOR_TEXT_2);
        text_width -= 18;
    }
    int title_y = screen.y + (ROW_H - FONT_TITLE.line_height - FONT_SMALL.line_height) / 2;
    gfx_text(ui->canvas, &FONT_TITLE, text_x, title_y, library_track_title(track),
             current ? COLOR_ACCENT : COLOR_TEXT, text_width);
    char subtitle[64];
    text_format(subtitle, sizeof subtitle, numbered ? "%s" : "%s \xE2\x80\xA2 %s",
                library_artist(album.artist), album.title);
    gfx_text(ui->canvas, &FONT_SMALL, text_x, title_y + FONT_TITLE.line_height, subtitle,
             COLOR_TEXT_2, text_width);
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
