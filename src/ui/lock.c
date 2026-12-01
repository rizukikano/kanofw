#include "ui.h"

enum {
    ART = 150,
    ART_X = (SCREEN_W - ART) / 2,
    ART_Y = 40,
    TITLE_Y = 200,
    ARTIST_Y = 224,
    BAR_X = 28,
    BAR_W = SCREEN_W - 2 * BAR_X,
    BAR_Y = 254,
    TIME_Y = 260,
    STATE_Y = 284,
    HINT_Y = 304,
    TEXT_W = SCREEN_W - 32
};

static void draw_hint(const App *app, Canvas *canvas)
{
    int progress = app_unlock_progress(app);
    if (progress == 0) {
        gfx_text_centered(canvas, &FONT_SMALL, SCREEN_W / 2, HINT_Y, "Scroll to unlock",
                          COLOR_TEXT_2, 0);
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

static void draw_progress(const App *app, Canvas *canvas, uint32_t duration)
{
    uint32_t position = app->player.position_ms;
    int filled = duration > 0 ? (int)((uint64_t)position * BAR_W / (duration * 1000)) : 0;
    filled = filled > BAR_W ? BAR_W : filled;
    gfx_round_rect(canvas, (Rect){BAR_X, BAR_Y - 1, BAR_W, 3}, 1, COLOR_TRACK);
    gfx_round_rect(canvas, (Rect){BAR_X, BAR_Y - 1, filled, 3}, 1, COLOR_TEXT);
    char text[8];
    format_time(text, position / 1000);
    gfx_text(canvas, &FONT_SMALL, BAR_X, TIME_Y, text, COLOR_TEXT_2, 0);
    format_time(text, duration);
    gfx_text_right(canvas, &FONT_SMALL, BAR_X + BAR_W, TIME_Y, text, COLOR_TEXT_2);
}

static void draw_playing(App *app, Canvas *canvas)
{
    const Track track = library_track(app_current_track(app));
    const Album album = library_album(track.album);
    gfx_gradient(canvas, (Rect){0, 0, SCREEN_W, SCREEN_H}, gfx_blend(album.cover_top, COLOR_BG, 120),
                 COLOR_BG);
    ui_cover(canvas, (Rect){ART_X, ART_Y, ART, ART}, 8, track.album);
    gfx_text_centered(canvas, &FONT_HEADING, SCREEN_W / 2, TITLE_Y,
                      library_track_title(app_current_track(app)), COLOR_TEXT, TEXT_W);
    gfx_text_centered(canvas, &FONT_BODY, SCREEN_W / 2, ARTIST_Y, library_artist(album.artist),
                      COLOR_TEXT_2, TEXT_W);
    draw_progress(app, canvas, track.seconds);
    gfx_icon_centered(canvas, app->player.playing ? &ICON_PAUSE_28 : &ICON_PLAY_ARROW_28,
                      SCREEN_W / 2, STATE_Y, COLOR_TEXT);
}

void lock_draw(App *app, Canvas *canvas)
{
    if (app_has_player(app)) {
        draw_playing(app, canvas);
    } else {
        draw_idle(canvas);
    }
    gfx_icon(canvas, &ICON_LOCK_24, MARGIN, 10, COLOR_TEXT_2);
    chrome_battery(canvas);
    draw_hint(app, canvas);
}
