#include <stddef.h>

#include "ui.h"

enum {
    ART = 160,
    ART_X = (SCREEN_W - ART) / 2,
    ART_Y = 42,
    TEXT_X = 20,
    TEXT_W = 172,
    TITLE_Y = 212,
    ARTIST_Y = 236,
    BAR_X = 20,
    BAR_W = 200,
    BAR_Y = 264,
    TIME_Y = 270,
    CONTROL_Y = 298,
    PLAY_RADIUS = 22,
    FOCUS_RADIUS = 18
};

static const int CONTROL_X[CONTROL_COUNT] = {208, 0, 30, 76, 120, 164, 210, 218};

static Rect control_rect(Control control)
{
    if (control == CONTROL_PROGRESS) {
        return (Rect){BAR_X - 4, BAR_Y - 8, BAR_W + 8, 16};
    }
    if (control == CONTROL_LIKE) {
        return (Rect){CONTROL_X[control] - 14, TITLE_Y - 2, 28, 28};
    }
    if (control == CONTROL_QUEUE) {
        return (Rect){CONTROL_X[control] - 16, 4, 32, 32};
    }
    int radius = control == CONTROL_PLAY ? PLAY_RADIUS : FOCUS_RADIUS;
    return (Rect){CONTROL_X[control] - radius, CONTROL_Y - radius, radius * 2, radius * 2};
}

static void draw_progress(Ui *ui, bool focused)
{
    const Player *player = &ui->app->player;
    uint32_t duration = library_track(app_current_track(ui->app)).seconds;
    uint32_t elapsed = player->position_ms / 1000;
    int filled = duration > 0 ? (int)((uint64_t)player->position_ms * BAR_W / (duration * 1000)) : 0;
    filled = filled > BAR_W ? BAR_W : filled;
    uint16_t lit = ui->app->scrubbing ? COLOR_ACCENT : COLOR_TEXT;
    gfx_round_rect(ui->canvas, (Rect){BAR_X, BAR_Y - 1, BAR_W, 3}, 1, COLOR_TRACK);
    gfx_round_rect(ui->canvas, (Rect){BAR_X, BAR_Y - 1, filled, 3}, 1, lit);
    gfx_circle(ui->canvas, BAR_X + filled, BAR_Y, focused ? 7 : 5, lit);
    char text[8];
    format_time(text, elapsed);
    gfx_text(ui->canvas, &FONT_SMALL, BAR_X, TIME_Y, text, COLOR_TEXT_2, 0);
    format_time(text, duration);
    gfx_text_right(ui->canvas, &FONT_SMALL, BAR_X + BAR_W, TIME_Y, text, COLOR_TEXT_2);
}

static const Icon *control_icon(const App *app, Control control)
{
    const Queue *queue = &app->player.queue;
    switch (control) {
    case CONTROL_LIKE:
        return app_is_liked(app, app_current_track(app)) ? &ICON_FAVORITE_24
                                                          : &ICON_FAVORITE_BORDER_24;
    case CONTROL_SHUFFLE:
        return &ICON_SHUFFLE_24;
    case CONTROL_PREVIOUS:
        return &ICON_SKIP_PREVIOUS_32;
    case CONTROL_PLAY:
        return app->player.playing ? &ICON_PAUSE_32 : &ICON_PLAY_ARROW_32;
    case CONTROL_NEXT:
        return &ICON_SKIP_NEXT_32;
    case CONTROL_REPEAT:
        return queue->repeat == REPEAT_ONE ? &ICON_REPEAT_ONE_24 : &ICON_REPEAT_24;
    case CONTROL_QUEUE:
        return &ICON_QUEUE_MUSIC_24;
    default:
        return NULL;
    }
}

static uint16_t control_color(const App *app, Control control)
{
    if (control == CONTROL_SHUFFLE) {
        return app->player.queue.shuffle ? COLOR_TEXT : COLOR_TEXT_3;
    }
    if (control == CONTROL_REPEAT) {
        return app->player.queue.repeat != REPEAT_OFF ? COLOR_TEXT : COLOR_TEXT_3;
    }
    return COLOR_TEXT;
}

static void draw_control(Ui *ui, Control control, Rect screen, bool focused)
{
    int center_x = screen.x + screen.w / 2;
    int center_y = screen.y + screen.h / 2;
    if (control == CONTROL_PLAY) {
        gfx_circle(ui->canvas, center_x, center_y, PLAY_RADIUS, COLOR_TEXT);
        if (focused) {
            gfx_round_frame(ui->canvas, (Rect){center_x - 27, center_y - 27, 54, 54}, 27, 2,
                            COLOR_TEXT);
        }
        gfx_icon_centered(ui->canvas, control_icon(ui->app, control), center_x, center_y,
                          COLOR_BLACK);
        return;
    }
    if (focused) {
        gfx_circle(ui->canvas, center_x, center_y, screen.w / 2, COLOR_SURFACE_HIGH);
    }
    gfx_icon_centered(ui->canvas, control_icon(ui->app, control), center_x, center_y,
                      control_color(ui->app, control));
}

static void draw_details(Ui *ui)
{
    int track = app_current_track(ui->app);
    const Track info_value = library_track(track);
    const Track *info = &info_value;
    const Album album_value = library_album(info->album);
    const Album *album = &album_value;
    Canvas *canvas = ui->canvas;
    gfx_icon(canvas, &ICON_EXPAND_MORE_28, 8, 6, COLOR_TEXT);
    gfx_text_centered(canvas, &FONT_SMALL, SCREEN_W / 2, 6, "PLAYING FROM", COLOR_TEXT_2, 0);
    gfx_text_centered(canvas, &FONT_LABEL, SCREEN_W / 2, 20, ui->app->player.source, COLOR_TEXT,
                      160);
    ui_cover(canvas, (Rect){ART_X, ART_Y, ART, ART}, 8, info->album);
    gfx_text(canvas, &FONT_HEADING, TEXT_X, TITLE_Y, library_track_title(track), COLOR_TEXT, TEXT_W);
    gfx_text(canvas, &FONT_BODY, TEXT_X, ARTIST_Y, library_artist(album->artist), COLOR_TEXT_2,
             TEXT_W);
}

void player_build(Ui *ui)
{
    if (ui->canvas != NULL) {
        draw_details(ui);
    }
    for (int control = 0; control < CONTROL_COUNT; control++) {
        Rect screen;
        bool focused;
        if (!ui_item(ui, control_rect((Control)control), -1, ITEM_CONTROL, control, &screen,
                     &focused)) {
            continue;
        }
        if (control == CONTROL_PROGRESS) {
            draw_progress(ui, focused);
        } else {
            draw_control(ui, (Control)control, screen, focused);
        }
    }
}
