#include "format.h"
#include "ui.h"

enum {
    ART_Y = (SCREEN_H - SCREEN_W) / 2,
    LINE_Y = ART_Y + SCREEN_W + 5,
    BAR_X = 16,
    BAR_W = SCREEN_W - 2 * BAR_X,
    BAR_Y = 307,
    PILL_W = 132,
    PILL_H = 24,
    PILL_X = (SCREEN_W - PILL_W) / 2,
    PILL_Y = ART_Y + SCREEN_W - PILL_H - 10,
    UNLOCK_W = PILL_W - 28,
    TEXT_W = SCREEN_W - 32
};

static void draw_hint(const App *app, Canvas *canvas)
{
    gfx_round_rect(canvas, (Rect){PILL_X, PILL_Y, PILL_W, PILL_H}, PILL_H / 2, COLOR_SURFACE);
    int progress = app_unlock_progress(app);
    if (progress == 0) {
        gfx_text_centered(canvas, &FONT_SMALL, SCREEN_W / 2,
                          PILL_Y + (PILL_H - FONT_SMALL.line_height) / 2, "Scroll to unlock",
                          COLOR_TEXT, 0);
        return;
    }
    Rect bar = {(SCREEN_W - UNLOCK_W) / 2, PILL_Y + PILL_H / 2 - 2, UNLOCK_W, 4};
    gfx_round_rect(canvas, bar, 2, COLOR_TRACK);
    bar.w = UNLOCK_W * progress / 100;
    gfx_round_rect(canvas, bar, 2, COLOR_ACCENT);
}

static void draw_idle(Canvas *canvas)
{
    gfx_circle(canvas, SCREEN_W / 2, 132, 30, COLOR_SURFACE);
    gfx_icon_centered(canvas, &ICON_LOCK_24, SCREEN_W / 2, 132, COLOR_TEXT);
    gfx_text_centered(canvas, &FONT_HEADING, SCREEN_W / 2, 178, "Locked", COLOR_TEXT, 0);
    gfx_text_centered(canvas, &FONT_BODY, SCREEN_W / 2, 204, "Nothing is playing", COLOR_TEXT_2, 0);
}

static void draw_playing(App *app, Canvas *canvas)
{
    int track = app_current_track(app);
    const Album album = library_album(library_track(track).album);
    ui_cover(canvas, (Rect){0, ART_Y, SCREEN_W, SCREEN_W}, 0, library_track(track).album);
    char line[160];
    text_format(line, sizeof line, "%s \xE2\x80\xA2 %s", library_track_title(track),
                library_artist(album.artist));
    gfx_text_centered(canvas, &FONT_BODY, SCREEN_W / 2, LINE_Y, line, COLOR_TEXT, TEXT_W);
    uint32_t duration = library_track(track).seconds;
    int filled = duration > 0 ? (int)((uint64_t)app->player.position_ms * BAR_W / (duration * 1000))
                              : 0;
    gfx_round_rect(canvas, (Rect){BAR_X, BAR_Y, BAR_W, 3}, 1, COLOR_TRACK);
    gfx_round_rect(canvas, (Rect){BAR_X, BAR_Y, filled > BAR_W ? BAR_W : filled, 3}, 1, COLOR_TEXT);
}

void lock_draw(App *app, Canvas *canvas)
{
    if (app_has_player(app)) {
        draw_playing(app, canvas);
    } else {
        draw_idle(canvas);
    }
    gfx_icon(canvas, &ICON_LOCK_16, MARGIN, 14, COLOR_TEXT_2);
    char volume[4];
    text_format(volume, sizeof volume, "%u", (unsigned)app->player.volume);
    int right = chrome_battery(canvas) - 6;
    gfx_text_right(canvas, &FONT_SMALL, right, 15, volume, COLOR_TEXT_2);
    gfx_icon(canvas, &ICON_VOLUME_UP_16, right - gfx_text_width(&FONT_SMALL, volume) - 19, 14,
             COLOR_TEXT_2);
    draw_hint(app, canvas);
}
