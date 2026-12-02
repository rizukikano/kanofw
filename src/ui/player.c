#include "audio.h"
#include "format.h"
#include "ui.h"

enum {
    HEADER_Y = 14,
    ART = 160,
    ART_X = (SCREEN_W - ART) / 2,
    ART_Y = 32,
    TEXT_X = 16,
    TEXT_W = SCREEN_W - 2 * TEXT_X,
    TITLE_Y = 198,
    ARTIST_Y = 221,
    STATUS_Y = 252,
    BAR_X = 16,
    BAR_W = SCREEN_W - 2 * BAR_X,
    BAR_Y = 274,
    TIME_Y = 279,
    UP_NEXT_Y = 298,
    LOSSY_LIMIT_KBPS = 400
};

static void format_info(const App *app, int track, char *text, size_t capacity)
{
    static const char *const NAMES[] = {"", "FLAC", "MP3", "WAV", "M4A"};
    const Track info = library_track(track);
    uint32_t rate;
    uint32_t bits;
    audio_output(&rate, &bits);
    bool lossy = info.format != 3 && info.kbps < LOSSY_LIMIT_KBPS;
    const char *name = info.format == 4 ? (lossy ? "AAC" : "ALAC") : NAMES[info.format < 5 ? info.format : 0];
    if (lossy || rate == 0 || !app->player.playing) {
        text_format(text, capacity, lossy ? "%s %uk" : "%s", name, (unsigned)info.kbps);
    } else if (rate % 1000 == 0) {
        text_format(text, capacity, "%s %u/%u", name, (unsigned)bits, (unsigned)(rate / 1000));
    } else {
        text_format(text, capacity, "%s %u/%u.%u", name, (unsigned)bits, (unsigned)(rate / 1000),
                    (unsigned)(rate % 1000 / 100));
    }
}

static void draw_header(const App *app, Canvas *canvas, int track)
{
    int right = chrome_battery(canvas) - 6;
    char text[24];
    format_info(app, track, text, sizeof text);
    gfx_text_right(canvas, &FONT_SMALL, right, HEADER_Y + 1, text, COLOR_TEXT_2);
    int width = right - gfx_text_width(&FONT_SMALL, text) - 8 - MARGIN;
    gfx_text(canvas, &FONT_LABEL, MARGIN, HEADER_Y - 1,
             library_album(library_track(track).album).title, COLOR_TEXT, width);
}

static void draw_status(const App *app, Canvas *canvas, int track)
{
    const Queue *queue = &app->player.queue;
    gfx_icon(canvas, &ICON_SHUFFLE_24, TEXT_X - 2, STATUS_Y - 12,
             queue->shuffle ? COLOR_TEXT : COLOR_TEXT_3);
    gfx_icon(canvas, queue->repeat == REPEAT_ONE ? &ICON_REPEAT_ONE_24 : &ICON_REPEAT_24,
             TEXT_X + 30, STATUS_Y - 12, queue->repeat != REPEAT_OFF ? COLOR_TEXT : COLOR_TEXT_3);
    bool liked = app_is_liked(app, track);
    gfx_icon(canvas, liked ? &ICON_FAVORITE_24 : &ICON_FAVORITE_BORDER_24, TEXT_X + 62,
             STATUS_Y - 12, liked ? COLOR_ACCENT : COLOR_TEXT_3);
    char text[12];
    text_format(text, sizeof text, "vol. %u", (unsigned)app->player.volume);
    gfx_text_right(canvas, &FONT_BODY, TEXT_X + TEXT_W, STATUS_Y - FONT_BODY.line_height / 2, text,
                   COLOR_TEXT_2);
}

static void draw_progress(const App *app, Canvas *canvas, uint32_t duration)
{
    uint32_t position = app->player.position_ms;
    int filled = duration > 0 ? (int)((uint64_t)position * BAR_W / (duration * 1000)) : 0;
    filled = filled > BAR_W ? BAR_W : filled;
    gfx_round_rect(canvas, (Rect){BAR_X, BAR_Y - 1, BAR_W, 3}, 1, COLOR_TRACK);
    gfx_round_rect(canvas, (Rect){BAR_X, BAR_Y - 1, filled, 3}, 1, COLOR_TEXT);
    char elapsed[8];
    char total[8];
    char text[20];
    format_time(elapsed, position / 1000);
    format_time(total, duration);
    text_format(text, sizeof text, "%s / %s", elapsed, total);
    gfx_text(canvas, &FONT_SMALL, BAR_X, TIME_Y, text, COLOR_TEXT_2, 0);
    if (!app->player.playing) {
        gfx_text_right(canvas, &FONT_SMALL, BAR_X + BAR_W, TIME_Y, "Paused", COLOR_ACCENT);
    }
}

static int next_track(const Queue *queue)
{
    if (queue->repeat == REPEAT_ONE) {
        return queue->order[queue->position];
    }
    if (queue->position + 1 < queue->count) {
        return queue->order[queue->position + 1];
    }
    return queue->repeat == REPEAT_ALL && queue->count > 0 ? queue->order[0] : -1;
}

static void draw_up_next(const App *app, Canvas *canvas)
{
    gfx_fill(canvas, (Rect){0, UP_NEXT_Y, SCREEN_W, SCREEN_H - UP_NEXT_Y}, COLOR_SURFACE);
    int y = UP_NEXT_Y + (SCREEN_H - UP_NEXT_Y - FONT_SMALL.line_height) / 2;
    gfx_text(canvas, &FONT_SMALL, MARGIN, y, "Up next", COLOR_TEXT_2, 0);
    int x = MARGIN + gfx_text_width(&FONT_SMALL, "Up next") + 8;
    int next = next_track(&app->player.queue);
    gfx_text(canvas, &FONT_SMALL, x, y, next >= 0 ? library_track_title(next) : "End of the queue",
             COLOR_TEXT, SCREEN_W - MARGIN - x);
}

void player_build(Ui *ui)
{
    if (ui->canvas == NULL) {
        return;
    }
    Canvas *canvas = ui->canvas;
    const App *app = ui->app;
    int track = app_current_track(app);
    const Track info = library_track(track);
    draw_header(app, canvas, track);
    ui_cover(canvas, (Rect){ART_X, ART_Y, ART, ART}, 8, info.album);
    gfx_text(canvas, &FONT_HEADING, TEXT_X, TITLE_Y, library_track_title(track), COLOR_TEXT, TEXT_W);
    gfx_text(canvas, &FONT_BODY, TEXT_X, ARTIST_Y,
             library_artist(library_album(info.album).artist), COLOR_TEXT_2, TEXT_W);
    draw_status(app, canvas, track);
    draw_progress(app, canvas, info.seconds);
    draw_up_next(app, canvas);
}
