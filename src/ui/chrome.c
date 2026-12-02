#include "format.h"

#include "device.h"
#include "wireless.h"
#include "ui.h"

enum {
    TAB_COUNT = 4,
    TAB_WIDTH = SCREEN_W / TAB_COUNT,
    VOLUME_BAR_X = 72,
    VOLUME_BAR_W = 104
};

static const char *const TAB_LABELS[TAB_COUNT] = {"Home", "All songs", "Playlist", "Settings"};

static const Icon *tab_icon(int tab)
{
    static const Icon *const ICONS[TAB_COUNT] = {&ICON_HOME_24, &ICON_LIBRARY_MUSIC_24,
                                                 &ICON_QUEUE_MUSIC_24, &ICON_SETTINGS_24};
    return ICONS[tab];
}

static int content_bottom(const App *app)
{
    Rect viewport = app_viewport(app);
    return viewport.y + viewport.h;
}

enum {
    BATTERY_ICON_AND_PERCENT,
    BATTERY_ICON,
    BATTERY_PERCENT,
    BATTERY_HIDDEN
};

static int battery_style;

void chrome_set_battery_style(int style)
{
    battery_style = style;
}

const char *chrome_battery_style_name(int style)
{
    static const char *const NAMES[BATTERY_STYLES] = {"Icon and %", "Icon only", "Percent only",
                                                      "Hidden"};
    return NAMES[style];
}

int chrome_battery(Canvas *canvas)
{
    BatteryState battery = device_battery();
    if (!battery.known) {
        return SCREEN_W - MARGIN;
    }
    int right = SCREEN_W - MARGIN;
    int left = right;
    int body_y = 16;
    uint16_t color = battery.charging ? RGB565(0x3D, 0xDC, 0x84)
                     : battery.percent <= 15 ? COLOR_ACCENT
                                             : COLOR_TEXT;
    bool icon = battery_style == BATTERY_ICON_AND_PERCENT || battery_style == BATTERY_ICON;
    bool percent = battery_style == BATTERY_ICON_AND_PERCENT || battery_style == BATTERY_PERCENT;
    if (icon) {
        int body_x = right - 24;
        gfx_round_frame(canvas, (Rect){body_x, body_y, 21, 11}, 2, 1, COLOR_TEXT_2);
        gfx_fill(canvas, (Rect){body_x + 21, body_y + 3, 2, 5}, COLOR_TEXT_2);
        int fill = 17 * battery.percent / 100;
        gfx_fill(canvas, (Rect){body_x + 2, body_y + 2, fill > 0 ? fill : 1, 7}, color);
        left = body_x;
    }
    if (percent) {
        char text[8];
        text_format(text, sizeof text, "%u%%", (unsigned)battery.percent);
        int edge = icon ? left - 4 : right;
        gfx_text_right(canvas, &FONT_SMALL, edge, body_y - 1, text,
                       icon ? COLOR_TEXT_2 : color == COLOR_TEXT ? COLOR_TEXT_2 : color);
        left = edge - gfx_text_width(&FONT_SMALL, text);
    }
    WirelessState wireless = wireless_state();
    if (wireless != WIRELESS_OFF && wireless != WIRELESS_NO_REPLY) {
        left -= 18;
        gfx_icon(canvas, &ICON_BLUETOOTH_16, left, body_y - 3,
                 wireless == WIRELESS_CONNECTED ? COLOR_TEXT : COLOR_TEXT_2);
    }
    return left;
}

int chrome_volume(const App *app, Canvas *canvas)
{
    char text[4];
    text_format(text, sizeof text, "%u", (unsigned)app->player.volume);
    int right = chrome_battery(canvas) - 6;
    gfx_text_right(canvas, &FONT_SMALL, right, 15, text, COLOR_TEXT_2);
    int left = right - gfx_text_width(&FONT_SMALL, text) - 19;
    gfx_icon(canvas, &ICON_VOLUME_UP_16, left, 14, COLOR_TEXT_2);
    return left;
}

static void status_row(const App *app, Canvas *canvas, int limit)
{
    int right = chrome_volume(app, canvas) - 4;
    if (app_has_player(app) && right - 18 >= limit) {
        right -= 18;
        gfx_icon(canvas, app->player.playing ? &ICON_GRAPHIC_EQ_18 : &ICON_PLAY_ARROW_16, right,
                 13, app->player.playing ? COLOR_ACCENT : COLOR_TEXT_2);
        right -= 4;
    }
    const char *gain = app->high_gain ? "Hi" : "Lo";
    if (right - gfx_text_width(&FONT_SMALL, gain) >= limit) {
        gfx_text_right(canvas, &FONT_SMALL, right, 15, gain,
                       app->high_gain ? COLOR_ACCENT : COLOR_TEXT_2);
    }
}

void chrome_header(App *app, Canvas *canvas)
{
    View *view = app_view(app);
    if (!app_root_view(view)) {
        gfx_icon(canvas, &ICON_ARROW_BACK_24, 10, 10, COLOR_TEXT);
        if (view->scroll_y > 40) {
            gfx_text(canvas, &FONT_TITLE, 44, 13, app_view_title(app, view), COLOR_TEXT, 180);
        }
        return;
    }
    gfx_fill(canvas, (Rect){0, 0, SCREEN_W, HEADER_H}, COLOR_BG);
    const char *title = app_view_title(app, view);
    gfx_text(canvas, &FONT_DISPLAY, MARGIN, 9, title, COLOR_TEXT, 0);
    status_row(app, canvas, MARGIN + gfx_text_width(&FONT_DISPLAY, title) + 2);
}

void chrome_nav(App *app, Canvas *canvas)
{
    gfx_fill(canvas, (Rect){0, NAV_Y, SCREEN_W, NAV_H}, COLOR_BG);
    gfx_fill(canvas, (Rect){0, NAV_Y, SCREEN_W, 1}, COLOR_SURFACE);
    for (int tab = 0; tab < TAB_COUNT; tab++) {
        int center_x = TAB_WIDTH * tab + TAB_WIDTH / 2;
        bool focused = app->nav_focused && app->nav_focus == tab + 1;
        uint16_t color = app->tab == tab ? COLOR_TEXT : COLOR_TEXT_2;
        if (focused) {
            gfx_round_rect(canvas, (Rect){center_x - 30, NAV_Y + 3, 60, 28}, 14, COLOR_SURFACE_HIGH);
            color = COLOR_TEXT;
        }
        gfx_icon_centered(canvas, tab_icon(tab), center_x, NAV_Y + 17, color);
        gfx_text_centered(canvas, &FONT_SMALL, center_x, NAV_Y + 31, TAB_LABELS[tab], color, 0);
    }
}

static void volume_overlay(App *app, Canvas *canvas)
{
    Rect pill = {(SCREEN_W - 188) / 2, 8, 188, 34};
    gfx_round_rect(canvas, pill, 17, COLOR_SURFACE_HIGH);
    gfx_icon_centered(canvas, &ICON_VOLUME_UP_20, pill.x + 22, pill.y + 17, COLOR_TEXT);
    int filled = app->player.volume * VOLUME_BAR_W / APP_VOLUME_MAX;
    gfx_round_rect(canvas, (Rect){pill.x + 40, pill.y + 16, VOLUME_BAR_W, 3}, 1, COLOR_TRACK);
    gfx_round_rect(canvas, (Rect){pill.x + 40, pill.y + 16, filled, 3}, 1, COLOR_TEXT);
    char text[4];
    text_format(text, sizeof text, "%u", (unsigned)app->player.volume);
    gfx_text_right(canvas, &FONT_LABEL, pill.x + pill.w - 14,
                   pill.y + (pill.h - FONT_LABEL.line_height) / 2, text, COLOR_TEXT);
}

static void toast(App *app, Canvas *canvas)
{
    int width = gfx_text_width(&FONT_BODY, app->toast) + 32;
    width = width > SCREEN_W - 24 ? SCREEN_W - 24 : width;
    bool on_player = app_view(app)->kind == VIEW_PLAYER;
    int bottom = on_player ? 196 : content_bottom(app) - 10;
    Rect pill = {(SCREEN_W - width) / 2, bottom - 34, width, 34};
    gfx_round_rect(canvas, pill, 6, COLOR_SURFACE_HIGH);
    gfx_text_centered(canvas, &FONT_BODY, SCREEN_W / 2, pill.y + (34 - FONT_BODY.line_height) / 2,
                      app->toast, COLOR_TEXT, width - 24);
}

enum {
    LETTER_BOX = 72
};

void chrome_overlays(App *app, Canvas *canvas)
{
    if (app->toast_until != 0) {
        toast(app, canvas);
    }
    if (app->volume_until != 0) {
        volume_overlay(app, canvas);
    }
    if (app->picking) {
        Rect box = {(SCREEN_W - LETTER_BOX) / 2, 100, LETTER_BOX, LETTER_BOX + 26};
        gfx_round_rect(canvas, box, 14, COLOR_SURFACE_HIGH);
        gfx_text_centered(canvas, &FONT_DISPLAY, SCREEN_W / 2,
                          box.y + (LETTER_BOX - FONT_DISPLAY.line_height) / 2, app->letter,
                          COLOR_TEXT, LETTER_BOX);
        gfx_text_centered(canvas, &FONT_SMALL, SCREEN_W / 2, box.y + LETTER_BOX - 4, "OK: jump",
                          COLOR_TEXT_2, LETTER_BOX);
    }
}
