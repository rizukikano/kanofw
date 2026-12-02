#include "format.h"
#include "ui.h"

enum {
    ART_Y = (SCREEN_H - SCREEN_W) / 2,
    LINE_Y = ART_Y + SCREEN_W + 5,
    BAR_X = 28,
    HINT_Y = 302,
    TEXT_W = SCREEN_W - 32
};

static void draw_hint(const App *app, Canvas *canvas, uint16_t ink)
{
    int progress = app_unlock_progress(app);
    if (progress == 0) {
        gfx_text_centered(canvas, &FONT_SMALL, SCREEN_W / 2, HINT_Y, "Scroll to unlock", ink,
                          0);
        return;
    }
    int width = (SCREEN_W - 2 * BAR_X) * progress / 100;
    gfx_round_rect(canvas, (Rect){BAR_X, HINT_Y + 5, SCREEN_W - 2 * BAR_X, 4}, 2, COLOR_TRACK);
    gfx_round_rect(canvas, (Rect){BAR_X, HINT_Y + 5, width, 4}, 2, COLOR_ACCENT);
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
}

void lock_draw(App *app, Canvas *canvas)
{
    uint16_t ink = COLOR_TEXT_2;
    if (app_has_player(app)) {
        draw_playing(app, canvas);
    } else {
        draw_idle(canvas);
    }
    gfx_icon(canvas, &ICON_LOCK_24, MARGIN, 8, ink);
    char volume[12];
    text_format(volume, sizeof volume, "vol. %u", (unsigned)app->player.volume);
    gfx_text_right(canvas, &FONT_SMALL, chrome_battery(canvas) - 6, 15, volume, ink);
    draw_hint(app, canvas, ink);
}
