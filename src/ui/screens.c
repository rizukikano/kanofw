#include "device.h"
#include "format.h"
#include "wireless.h"

#include "ui.h"

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION 0
#endif

enum {
    CHIP_Y = 8,
    CHIP_GAP = 8,
    HOME_CARD = 100,
    HOME_CARD_STRIDE = 112,
    ARTIST_STRIDE = 100,
    GRID_CARD = 104,
    GRID_GAP = 8,
    TRACK_ROW = 54,
    NUMBERED_ROW = 48,
    PILL_H = 36,
    PILL_W = 104,
    SECTION_GAP = 32,
    QUICK_PICKS = 6,
    SETTING_ROW = 56,
    INFO_ROW = 30,
    EQ_BAND_ROW = 52,
    USB_ROW = 50,
    WIRELESS_ROW = 40
};

static int chip_row(Ui *ui, const char *const *labels, const int *actions, int count, int selected)
{
    int x = MARGIN;
    for (int index = 0; index < count; index++) {
        x += ui_chip(ui, x, CHIP_Y, labels[index], index == selected, actions[index]) + CHIP_GAP;
    }
    return CHIP_Y + 30;
}

static void listen_again_order(const App *app, int *albums, int *count)
{
    *count = 0;
    bool used[1024] = {false};
    for (int album = 0; album < library_album_count() && *count < 8; album++) {
        if (app_album_liked(app, album)) {
            used[album] = true;
            albums[(*count)++] = album;
        }
    }
    for (int index = 0; index < app->history_count && *count < 8; index++) {
        int album = library_track(app->history[index]).album;
        if (!used[album]) {
            used[album] = true;
            albums[(*count)++] = album;
        }
    }
    for (int album = 0; album < library_album_count() && *count < 8; album++) {
        if (!used[album]) {
            used[album] = true;
            albums[(*count)++] = album;
        }
    }
}

static void track_rows(Ui *ui, int y, const TrackList *list, bool numbered)
{
    int height = numbered ? NUMBERED_ROW : TRACK_ROW;
    for (int index = 0; index < list->count; index++) {
        ui_track_row(ui, y + index * height, index, list->tracks[index], numbered);
    }
}

static void bottom_padding(Ui *ui, int y)
{
    Rect screen;
    ui_deco(ui, (Rect){0, y, SCREEN_W, MARGIN}, -1, &screen);
}

static bool build_no_music(Ui *ui)
{
    if (library_track_count() > 0) {
        return false;
    }
    ui_empty(ui, 60, "No music found", "Copy music to the SD card");
    return true;
}

static void build_home(Ui *ui)
{
    if (build_no_music(ui)) {
        return;
    }
    static const char *const labels[] = {"Shuffle all", "Liked songs", "History", "Albums",
                                         "Artists"};
    static const int actions[] = {ACTION_SHUFFLE_ALL, ACTION_OPEN_LIKED, ACTION_OPEN_HISTORY,
                                  ACTION_GO_ALBUMS, ACTION_GO_ARTISTS};
    int y = chip_row(ui, labels, actions, 5, -1) + 14;
    ui_section(ui, y, "Listen again");
    y += SECTION_GAP;
    int albums[8];
    int count;
    listen_again_order(ui->app, albums, &count);
    for (int index = 0; index < count; index++) {
        ui_album_card(ui, MARGIN + index * HOME_CARD_STRIDE, y, HOME_CARD, albums[index], 1);
    }
    y += HOME_CARD + 6 + FONT_LABEL.line_height + FONT_SMALL.line_height + 18;
    ui_section(ui, y, "Quick picks");
    y += SECTION_GAP;
    TrackList list;
    app_view_tracks(ui->app, ui->view, &list);
    track_rows(ui, y, &list, false);
    y += list.count * TRACK_ROW + 18;
    ui_section(ui, y, "Your artists");
    y += SECTION_GAP;
    for (int artist = 0; artist < library_artist_count() && artist < 12; artist++) {
        ui_artist_card(ui, MARGIN + artist * ARTIST_STRIDE, y, artist, 2);
    }
    bottom_padding(ui, y + 84 + 6 + FONT_LABEL.line_height);
}

static void explore_button(Ui *ui, Rect rect, const Icon *icon, const char *label, int action)
{
    Rect screen;
    bool focused;
    if (!ui_item(ui, rect, -1, ITEM_ACTION, action, &screen, &focused)) {
        return;
    }
    gfx_round_rect(ui->canvas, screen, 8, focused ? COLOR_SURFACE_HIGH : COLOR_SURFACE);
    if (focused) {
        gfx_round_frame(ui->canvas, (Rect){screen.x - 3, screen.y - 3, rect.w + 6, rect.h + 6}, 11,
                        3, COLOR_TEXT);
    }
    gfx_icon(ui->canvas, icon, screen.x + 10, screen.y + 10, COLOR_TEXT);
    gfx_text(ui->canvas, &FONT_LABEL, screen.x + 10, screen.y + rect.h - FONT_LABEL.line_height - 8,
             label, COLOR_TEXT, rect.w - 14);
}

static void build_explore(Ui *ui)
{
    if (build_no_music(ui)) {
        return;
    }
    enum { BUTTON_W = 68, BUTTON_H = 64, TILE_W = 104, TILE_H = 44, TILE_STRIDE = 52 };
    explore_button(ui, (Rect){MARGIN, 8, BUTTON_W, BUTTON_H}, &ICON_SHUFFLE_24, "Shuffle",
                   ACTION_SHUFFLE_ALL);
    explore_button(ui, (Rect){MARGIN + 74, 8, BUTTON_W, BUTTON_H}, &ICON_FAVORITE_24, "Liked",
                   ACTION_OPEN_LIKED);
    explore_button(ui, (Rect){MARGIN + 148, 8, BUTTON_W, BUTTON_H}, &ICON_HISTORY_24, "History",
                   ACTION_OPEN_HISTORY);
    int y = 8 + BUTTON_H + 20;
    ui_section(ui, y, "Moods & genres");
    y += SECTION_GAP;
    for (int genre = 0; genre < library_genre_count(); genre++) {
        Rect rect = {MARGIN + (genre % 2) * (TILE_W + GRID_GAP), y + (genre / 2) * TILE_STRIDE,
                     TILE_W, TILE_H};
        ui_tile(ui, rect, library_genre(genre), library_genre_color(genre), ITEM_GENRE, genre);
    }
    bottom_padding(ui, y + (library_genre_count() + 1) / 2 * TILE_STRIDE);
}

static int albums_by(int artist)
{
    int count = 0;
    for (int album = 0; album < library_album_count(); album++) {
        count += library_album(album).artist == artist;
    }
    return count;
}

static void artist_row(Ui *ui, int y, int artist)
{
    enum { ROW = 64, RADIUS = 26 };
    Rect screen;
    bool focused;
    if (!ui_item(ui, (Rect){4, y, SCREEN_W - 8, ROW}, -1, ITEM_ARTIST, artist, &screen, &focused)) {
        return;
    }
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 8, COLOR_ROW_FOCUS);
    }
    ui_avatar(ui->canvas, screen.x + 8 + RADIUS, screen.y + ROW / 2, RADIUS, artist);
    char detail[24];
    int albums = albums_by(artist);
    text_format(detail, sizeof detail, albums == 1 ? "%d album" : "%d albums", albums);
    int text_y = screen.y + (ROW - FONT_TITLE.line_height - FONT_SMALL.line_height) / 2;
    gfx_text(ui->canvas, &FONT_TITLE, screen.x + 72, text_y, library_artist(artist), COLOR_TEXT,
             SCREEN_W - 96);
    gfx_text(ui->canvas, &FONT_SMALL, screen.x + 72, text_y + FONT_TITLE.line_height, detail,
             COLOR_TEXT_2, SCREEN_W - 96);
}

static void playlist_row(Ui *ui, int y, int playlist)
{
    enum { ROW = 64, ART = 48 };
    Rect screen;
    bool focused;
    if (!ui_item(ui, (Rect){4, y, SCREEN_W - 8, ROW}, -1, ITEM_PLAYLIST, playlist, &screen,
                 &focused)) {
        return;
    }
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 8, COLOR_ROW_FOCUS);
    }
    Rect art = {screen.x + 8, screen.y + (ROW - ART) / 2, ART, ART};
    gfx_round_rect(ui->canvas, art, 6, COLOR_SURFACE_HIGH);
    gfx_icon_centered(ui->canvas, &ICON_QUEUE_MUSIC_24, art.x + ART / 2, art.y + ART / 2,
                      COLOR_TEXT);
    char detail[24];
    int songs = library_playlist_size(playlist);
    text_format(detail, sizeof detail, songs == 1 ? "%d song" : "%d songs", songs);
    int text_y = screen.y + (ROW - FONT_TITLE.line_height - FONT_SMALL.line_height) / 2;
    gfx_text(ui->canvas, &FONT_TITLE, screen.x + 68, text_y, library_playlist_name(playlist),
             COLOR_TEXT, SCREEN_W - 92);
    gfx_text(ui->canvas, &FONT_SMALL, screen.x + 68, text_y + FONT_TITLE.line_height, detail,
             COLOR_TEXT_2, SCREEN_W - 92);
}

static void build_library(Ui *ui)
{
    if (build_no_music(ui)) {
        return;
    }
    static const char *const labels[] = {"Albums", "Artists", "Songs", "Playlists"};
    static const int actions[] = {ACTION_LIBRARY_ALBUMS, ACTION_LIBRARY_ARTISTS,
                                  ACTION_LIBRARY_SONGS, ACTION_LIBRARY_PLAYLISTS};
    int y = chip_row(ui, labels, actions, 4, ui->app->library_chip) + 14;
    if (ui->app->library_chip == 3) {
        for (int playlist = 0; playlist < library_playlist_count(); playlist++) {
            playlist_row(ui, y + playlist * 64, playlist);
        }
        if (library_playlist_count() == 0) {
            ui_empty(ui, y + 10, "No playlists", "Put .m3u or .m3u8 files on the card");
        }
        bottom_padding(ui, y + library_playlist_count() * 64);
        return;
    }
    if (ui->app->library_chip == 0) {
        int stride = GRID_CARD + 6 + FONT_LABEL.line_height + FONT_SMALL.line_height + 14;
        for (int album = 0; album < library_album_count(); album++) {
            ui_album_card(ui, MARGIN + (album % 2) * (GRID_CARD + GRID_GAP),
                          y + (album / 2) * stride, GRID_CARD, album, -1);
        }
        bottom_padding(ui, y + (library_album_count() + 1) / 2 * stride);
    } else if (ui->app->library_chip == 1) {
        for (int artist = 0; artist < library_artist_count(); artist++) {
            artist_row(ui, y + artist * 64, artist);
        }
        bottom_padding(ui, y + library_artist_count() * 64);
    } else {
        TrackList list;
        app_view_tracks(ui->app, ui->view, &list);
        track_rows(ui, y, &list, false);
        bottom_padding(ui, y + list.count * TRACK_ROW);
    }
}

static int play_buttons(Ui *ui, int y)
{
    ui_pill(ui, (Rect){MARGIN, y, PILL_W, PILL_H}, "Play", &ICON_PLAY_ARROW_16, true,
            ACTION_PLAY_VIEW);
    ui_pill(ui, (Rect){MARGIN + PILL_W + GRID_GAP, y, PILL_W, PILL_H}, "Shuffle",
            &ICON_SHUFFLE_16, false, ACTION_SHUFFLE_VIEW);
    return y + PILL_H + 12;
}

static uint32_t total_minutes(const TrackList *list)
{
    uint32_t seconds = 0;
    for (int index = 0; index < list->count; index++) {
        seconds += library_track(list->tracks[index]).seconds;
    }
    return (seconds + 30) / 60;
}

static void centered_line(Ui *ui, int y, const Font *font, const char *text, uint16_t color)
{
    Rect screen;
    if (ui_deco(ui, (Rect){MARGIN, y, SCREEN_W - 2 * MARGIN, font->line_height}, -1, &screen)) {
        gfx_text_centered(ui->canvas, font, SCREEN_W / 2, screen.y, text, color, screen.w);
    }
}

static int like_album_row(Ui *ui, int y, int album)
{
    enum { ROW = 36 };
    Rect screen;
    bool focused;
    Rect rect = {MARGIN, y, SCREEN_W - 2 * MARGIN, ROW};
    if (ui_item(ui, rect, -1, ITEM_ACTION, ACTION_LIKE_ALBUM, &screen, &focused)) {
        bool liked = app_album_liked(ui->app, album);
        if (focused) {
            gfx_round_rect(ui->canvas, screen, 8, COLOR_ROW_FOCUS);
        }
        gfx_icon(ui->canvas, liked ? &ICON_FAVORITE_24 : &ICON_FAVORITE_BORDER_24, screen.x + 8,
                 screen.y + 6, liked ? COLOR_ACCENT : COLOR_TEXT_2);
        gfx_text(ui->canvas, &FONT_BODY, screen.x + 42, screen.y + 9,
                 liked ? "In your liked albums" : "Add to liked albums",
                 liked ? COLOR_TEXT : COLOR_TEXT_2, screen.w - 50);
    }
    return y + ROW + 6;
}

static void build_album(Ui *ui)
{
    enum { ART = 120 };
    int album = ui->view->arg;
    const Album info_value = library_album(album);
    const Album *info = &info_value;
    Rect screen;
    if (ui_deco(ui, (Rect){(SCREEN_W - ART) / 2, 4, ART, ART}, -1, &screen)) {
        ui_cover(ui->canvas, screen, 8, album);
    }
    int y = 4 + ART + 10;
    centered_line(ui, y, &FONT_HEADING, info->title, COLOR_TEXT);
    y += FONT_HEADING.line_height + 2;
    char line[80];
    text_format(line, sizeof line, "Album \xE2\x80\xA2 %s \xE2\x80\xA2 %u", library_artist(info->artist),
             (unsigned)info->year);
    centered_line(ui, y, &FONT_SMALL, line, COLOR_TEXT_2);
    y += FONT_SMALL.line_height;
    TrackList list;
    app_view_tracks(ui->app, ui->view, &list);
    text_format(line, sizeof line, "%d songs \xE2\x80\xA2 %u minutes", list.count,
             (unsigned)total_minutes(&list));
    centered_line(ui, y, &FONT_SMALL, line, COLOR_TEXT_2);
    y = play_buttons(ui, y + FONT_SMALL.line_height + 12);
    y = like_album_row(ui, y, album);
    track_rows(ui, y, &list, true);
    bottom_padding(ui, y + list.count * NUMBERED_ROW);
}

static void build_artist(Ui *ui)
{
    enum { RADIUS = 54 };
    int artist = ui->view->arg;
    Rect screen;
    if (ui_deco(ui, (Rect){SCREEN_W / 2 - RADIUS, 4, RADIUS * 2, RADIUS * 2}, -1, &screen)) {
        ui_avatar(ui->canvas, SCREEN_W / 2, screen.y + RADIUS, RADIUS, artist);
    }
    int y = 4 + RADIUS * 2 + 10;
    centered_line(ui, y, &FONT_DISPLAY, library_artist(artist), COLOR_TEXT);
    y += FONT_DISPLAY.line_height;
    TrackList list;
    app_view_tracks(ui->app, ui->view, &list);
    char line[48];
    text_format(line, sizeof line, "%d albums \xE2\x80\xA2 %d songs", albums_by(artist), list.count);
    centered_line(ui, y, &FONT_SMALL, line, COLOR_TEXT_2);
    y = play_buttons(ui, y + FONT_SMALL.line_height + 12) + 6;
    ui_section(ui, y, "Albums");
    y += SECTION_GAP;
    int shown = 0;
    for (int album = 0; album < library_album_count(); album++) {
        if (library_album(album).artist == artist) {
            ui_album_card(ui, MARGIN + shown++ * HOME_CARD_STRIDE, y, HOME_CARD, album, 1);
        }
    }
    y += HOME_CARD + 6 + FONT_LABEL.line_height + FONT_SMALL.line_height + 18;
    ui_section(ui, y, "Songs");
    y += SECTION_GAP;
    track_rows(ui, y, &list, false);
    bottom_padding(ui, y + list.count * TRACK_ROW);
}

static void build_tracks(Ui *ui)
{
    Rect screen;
    const char *title = app_view_title(ui->app, ui->view);
    if (ui_deco(ui, (Rect){MARGIN, 4, SCREEN_W - 2 * MARGIN, FONT_DISPLAY.line_height}, -1,
                &screen)) {
        gfx_text(ui->canvas, &FONT_DISPLAY, screen.x, screen.y, title, COLOR_TEXT, screen.w);
    }
    TrackList list;
    app_view_tracks(ui->app, ui->view, &list);
    char line[32];
    text_format(line, sizeof line, list.count == 1 ? "%d song" : "%d songs", list.count);
    int y = 4 + FONT_DISPLAY.line_height;
    if (ui_deco(ui, (Rect){MARGIN, y, SCREEN_W - 2 * MARGIN, FONT_SMALL.line_height}, -1,
                &screen)) {
        gfx_text(ui->canvas, &FONT_SMALL, screen.x, screen.y, line, COLOR_TEXT_2, 0);
    }
    y += FONT_SMALL.line_height + 12;
    bool queue = (ui->view->arg & 0xF) == SOURCE_QUEUE;
    if (queue && list.count > 0) {
        if (ui_deco(ui, (Rect){MARGIN, y - 6, SCREEN_W - 2 * MARGIN, FONT_SMALL.line_height}, -1,
                    &screen)) {
            gfx_text(ui->canvas, &FONT_SMALL, screen.x, screen.y,
                     "Tap to play from there \xE2\x80\xA2 hold to remove", COLOR_TEXT_3, screen.w);
        }
        y += FONT_SMALL.line_height + 4;
        track_rows(ui, y, &list, false);
        bottom_padding(ui, y + list.count * TRACK_ROW);
        return;
    }
    if (list.count == 0) {
        bool liked = (ui->view->arg & 0xF) == SOURCE_LIKED;
        ui_empty(ui, y + 10, liked ? "No liked songs yet" : "Nothing played yet",
                 liked ? "Tap the heart in Now Playing" : "Songs you play show up here");
        return;
    }
    y = play_buttons(ui, y);
    track_rows(ui, y, &list, false);
    bottom_padding(ui, y + list.count * TRACK_ROW);
}

static void brightness_row(Ui *ui, int y)
{
    Rect screen;
    bool focused;
    Rect rect = {MARGIN, y, SCREEN_W - 2 * MARGIN, SETTING_ROW};
    if (!ui_item(ui, rect, -1, ITEM_SETTING, SETTING_BRIGHTNESS, &screen, &focused)) {
        return;
    }
    bool adjusting = focused && ui->app->adjusting;
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 10, COLOR_ROW_FOCUS);
    }
    gfx_text(ui->canvas, &FONT_TITLE, screen.x + 10, screen.y + 8, "Brightness", COLOR_TEXT, 0);
    char value[8];
    text_format(value, sizeof value, "%u", (unsigned)ui->app->brightness);
    gfx_text_right(ui->canvas, &FONT_TITLE, screen.x + screen.w - 10, screen.y + 8, value,
                   adjusting ? COLOR_ACCENT : COLOR_TEXT_2);
    int bar_x = screen.x + 10;
    int bar_w = screen.w - 20;
    int bar_y = screen.y + SETTING_ROW - 16;
    gfx_round_rect(ui->canvas, (Rect){bar_x, bar_y, bar_w, 4}, 2, COLOR_TRACK);
    int filled = bar_w * ui->app->brightness / BRIGHTNESS_MAX;
    gfx_round_rect(ui->canvas, (Rect){bar_x, bar_y, filled, 4}, 2,
                   adjusting ? COLOR_ACCENT : COLOR_TEXT);
    if (adjusting) {
        gfx_circle(ui->canvas, bar_x + filled, bar_y + 2, 6, COLOR_TEXT);
    }
}

static void usb_row(Ui *ui, int y, int setting, const char *title, const char *hint)
{
    Rect screen;
    bool focused;
    Rect rect = {MARGIN, y, SCREEN_W - 2 * MARGIN, USB_ROW};
    if (!ui_item(ui, rect, -1, ITEM_SETTING, setting, &screen, &focused)) {
        return;
    }
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 10, COLOR_ROW_FOCUS);
    }
    gfx_text(ui->canvas, &FONT_TITLE, screen.x + 10, screen.y + 8, title, COLOR_TEXT, 0);
    gfx_text(ui->canvas, &FONT_SMALL, screen.x + 10, screen.y + 30, hint, COLOR_TEXT_2,
             screen.w - 20);
}

static void info_row(Ui *ui, int y, const char *label, const char *value);

static const char *wireless_text(WirelessState state, char *name, int capacity)
{
    switch (state) {
    case WIRELESS_OFF:
        return "Off";
    case WIRELESS_STARTING:
        return "Starting";
    case WIRELESS_READY:
        return "On";
    case WIRELESS_SCANNING:
        return "Searching";
    case WIRELESS_CONNECTING:
        return "Connecting";
    case WIRELESS_CONNECTED:
        return wireless_connected_name(name, capacity) ? name : "Connected";
    default:
        return "Not responding";
    }
}

static void wireless_row(Ui *ui, int y, int value, const char *label, const char *right,
                         uint16_t right_color)
{
    Rect screen;
    bool focused;
    Rect rect = {MARGIN, y, SCREEN_W - 2 * MARGIN, WIRELESS_ROW};
    if (!ui_item(ui, rect, -1, ITEM_SETTING, value, &screen, &focused)) {
        return;
    }
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 10, COLOR_ROW_FOCUS);
    }
    int right_width = gfx_text_width(&FONT_BODY, right);
    int label_width = screen.w - 24 - (right_width < 110 ? right_width : 110);
    gfx_text(ui->canvas, &FONT_TITLE, screen.x + 10, screen.y + 10, label, COLOR_TEXT, label_width);
    gfx_text_right(ui->canvas, &FONT_BODY, screen.x + screen.w - 10, screen.y + 12, right,
                   right_color);
}

static void bluetooth_settings_row(Ui *ui, int y)
{
    char name[WIRELESS_NAME_BYTES];
    WirelessState state = wireless_state();
    wireless_row(ui, y, SETTING_BT_OPEN, "Bluetooth", wireless_text(state, name, sizeof name),
                 state == WIRELESS_CONNECTED ? COLOR_ACCENT : COLOR_TEXT_2);
}

static void eq_value(Ui *ui, int right, int y, const char *text, bool editing)
{
    if (editing) {
        int width = gfx_text_width(&FONT_BODY, text) + 10;
        gfx_round_rect(ui->canvas, (Rect){right - width + 5, y - 2, width, FONT_BODY.line_height + 4},
                       6, COLOR_ACCENT);
    }
    gfx_text_right(ui->canvas, &FONT_BODY, right, y, text, editing ? COLOR_TEXT : COLOR_TEXT_2);
}

static void eq_band_row(Ui *ui, int y, int band)
{
    static const char *const KINDS[EQ_BANDS] = {"Low shelf", "Peak", "Peak", "Peak", "High shelf"};
    Rect screen;
    bool focused;
    Rect rect = {MARGIN, y, SCREEN_W - 2 * MARGIN, EQ_BAND_ROW};
    if (!ui_item(ui, rect, -1, ITEM_SETTING, SETTING_EQ_BAND + band, &screen, &focused)) {
        return;
    }
    const App *app = ui->app;
    int field = focused && app->eq_band == band ? app->eq_field : 0;
    if (focused) {
        gfx_round_rect(ui->canvas, screen, 10, COLOR_ROW_FOCUS);
    }
    EqBand entry = app->eq.bands[band];
    char text[16];
    text_format(text, sizeof text, "%u  %s", (unsigned)(band + 1), KINDS[band]);
    gfx_text(ui->canvas, &FONT_LABEL, screen.x + 10, screen.y + 6, text, COLOR_TEXT_2, 0);
    int line = screen.y + 26;
    unsigned hertz = EQ_FREQUENCY_HZ[entry.frequency];
    if (hertz >= 1000) {
        text_format(text, sizeof text, hertz % 1000 != 0 ? "%u.%u kHz" : "%u kHz", hertz / 1000,
                    hertz % 1000 / 100);
    } else {
        text_format(text, sizeof text, "%u Hz", hertz);
    }
    eq_value(ui, screen.x + 84, line, text, field == 1);
    text_format(text, sizeof text, "%s%u dB", entry.gain > 0 ? "+" : entry.gain < 0 ? "-" : "",
                (unsigned)(entry.gain < 0 ? -entry.gain : entry.gain));
    eq_value(ui, screen.x + 146, line, text, field == 2);
    text_format(text, sizeof text, "Q %u.%u", (unsigned)(EQ_Q_TENTHS[entry.q] / 10),
                (unsigned)(EQ_Q_TENTHS[entry.q] % 10));
    eq_value(ui, screen.x + screen.w - 10, line, text, field == 3);
}

static void build_eq(Ui *ui)
{
    int y = 6;
    Rect screen;
    if (ui_deco(ui, (Rect){MARGIN, y, SCREEN_W - 2 * MARGIN, FONT_DISPLAY.line_height}, -1,
                &screen)) {
        gfx_text(ui->canvas, &FONT_DISPLAY, screen.x, screen.y, "Equalizer", COLOR_TEXT, screen.w);
    }
    y += FONT_DISPLAY.line_height + 10;
    bool on = ui->app->eq.on;
    wireless_row(ui, y, SETTING_EQ_POWER, "Parametric EQ", on ? "On" : "Off",
                 on ? COLOR_ACCENT : COLOR_TEXT_2);
    y += WIRELESS_ROW + 4;
    int preset = app_eq_preset(ui->app);
    wireless_row(ui, y, SETTING_EQ_PRESET, "Preset", app_eq_preset_name(ui->app, preset),
                 COLOR_TEXT);
    y += WIRELESS_ROW + 4;
    for (int band = 0; band < EQ_BANDS; band++) {
        eq_band_row(ui, y, band);
        y += EQ_BAND_ROW + 2;
    }
    y += 4;
    for (int slot = 0; slot < SAVE_PRESETS; slot++) {
        char label[24];
        text_format(label, sizeof label, "Save as my preset %d", slot + 1);
        wireless_row(ui, y, SETTING_EQ_SAVE + slot, label,
                     ui->app->eq_slots[slot][0] != 0 ? "Saved" : "Empty", COLOR_TEXT_2);
        y += WIRELESS_ROW + 2;
    }
    wireless_row(ui, y, SETTING_EQ_RESET, "Reset all bands", "", COLOR_TEXT_2);
    bottom_padding(ui, y + WIRELESS_ROW + 8);
}

static void build_bluetooth(Ui *ui)
{
    int y = 6;
    Rect screen;
    if (ui_deco(ui, (Rect){MARGIN, y, SCREEN_W - 2 * MARGIN, FONT_DISPLAY.line_height}, -1,
                &screen)) {
        gfx_text(ui->canvas, &FONT_DISPLAY, screen.x, screen.y, "Bluetooth", COLOR_TEXT, screen.w);
    }
    y += FONT_DISPLAY.line_height + 10;
    char name[WIRELESS_NAME_BYTES];
    WirelessState state = wireless_state();
    bool on = state != WIRELESS_OFF && state != WIRELESS_NO_REPLY;
    wireless_row(ui, y, SETTING_BT_POWER, "Bluetooth",
                 state == WIRELESS_NO_REPLY ? "Not responding" : on ? "On" : "Off",
                 on ? COLOR_ACCENT : COLOR_TEXT_2);
    y += WIRELESS_ROW + 4;
    if (on) {
        wireless_row(ui, y, SETTING_BT_SCAN, "Search for devices",
                     state == WIRELESS_SCANNING ? "Searching" : "", COLOR_TEXT_2);
        y += WIRELESS_ROW + 4;
        const char *status = wireless_failed() ? "Could not connect"
                             : state == WIRELESS_CONNECTING ? "Connecting..."
                             : state == WIRELESS_CONNECTED
                                 ? wireless_text(state, name, sizeof name)
                                 : NULL;
        if (status != NULL) {
            info_row(ui, y, wireless_failed() || state == WIRELESS_CONNECTING ? "Status" : "Connected to",
                     status);
            y += INFO_ROW;
        }
        int count = wireless_list_count();
        if (count > 0) {
            y += 4;
            ui_section(ui, y, "Devices");
            y += SECTION_GAP;
        }
        for (int index = 0; index < count; index++) {
            WirelessEntry entry = wireless_list_entry(index);
            wireless_row(ui, y, SETTING_BT_DEVICE + index, entry.name,
                         entry.connected ? "Connected" : entry.saved ? "Saved" : "",
                         entry.connected ? COLOR_ACCENT : COLOR_TEXT_2);
            y += WIRELESS_ROW;
        }
    }
    bottom_padding(ui, y + 8);
}

static void info_row(Ui *ui, int y, const char *label, const char *value)
{
    Rect screen;
    if (!ui_deco(ui, (Rect){MARGIN, y, SCREEN_W - 2 * MARGIN, INFO_ROW}, -1, &screen)) {
        return;
    }
    gfx_text(ui->canvas, &FONT_BODY, screen.x + 10, screen.y + 6, label, COLOR_TEXT_2, 0);
    gfx_text_right(ui->canvas, &FONT_BODY, screen.x + screen.w - 10, screen.y + 6, value,
                   COLOR_TEXT);
}

static void power_row(Ui *ui, int y, int setting, const char *label, uint32_t duration_ms,
                      const char *none)
{
    char text[12];
    power_duration_text(text, sizeof text, duration_ms, none);
    wireless_row(ui, y, setting, label, text, duration_ms != 0 ? COLOR_TEXT : COLOR_TEXT_2);
}

static int power_rows(Ui *ui, int y)
{
    const App *app = ui->app;
    ui_section(ui, y, "Power");
    y += SECTION_GAP;
    power_row(ui, y, SETTING_SCREEN_TIMEOUT, "Screen off after",
              power_choice_ms(POWER_SCREEN_TIMEOUT, app->screen_timeout), "Never");
    y += WIRELESS_ROW;
    power_row(ui, y, SETTING_SLEEP_TIMER, "Sleep timer", (uint32_t)app->sleep_minutes * 60000u,
              "Off");
    y += WIRELESS_ROW;
    power_row(ui, y, SETTING_AUTO_OFF, "Turn off when idle",
              power_choice_ms(POWER_AUTO_OFF, app->auto_off), "Never");
    y += WIRELESS_ROW;
    wireless_row(ui, y, SETTING_UNPLUG_PAUSE, "Pause on unplug", app->pause_on_unplug ? "On" : "Off",
                 app->pause_on_unplug ? COLOR_TEXT : COLOR_TEXT_2);
    return y + WIRELESS_ROW + 8;
}

static void time_text(char *text, size_t capacity, uint32_t milliseconds, bool tenths)
{
    uint32_t seconds = milliseconds / 1000;
    if (tenths) {
        text_format(text, capacity, "%u:%02u.%u", (unsigned)(seconds / 60), (unsigned)(seconds % 60),
                    (unsigned)(milliseconds % 1000 / 100));
    } else if (seconds >= 3600) {
        text_format(text, capacity, "%u:%02u:%02u", (unsigned)(seconds / 3600),
                    (unsigned)(seconds / 60 % 60), (unsigned)(seconds % 60));
    } else {
        text_format(text, capacity, "%u:%02u", (unsigned)(seconds / 60), (unsigned)(seconds % 60));
    }
}

static void build_diagnostics(Ui *ui)
{
    const App *app = ui->app;
    int y = 6;
    Rect screen;
    if (ui_deco(ui, (Rect){MARGIN, y, SCREEN_W - 2 * MARGIN, FONT_DISPLAY.line_height}, -1,
                &screen)) {
        gfx_text(ui->canvas, &FONT_DISPLAY, screen.x, screen.y, "Diagnostics", COLOR_TEXT,
                 screen.w);
    }
    y += FONT_DISPLAY.line_height + 8;
    ui_section(ui, y, "Stopwatch");
    y += SECTION_GAP;
    char text[40];
    time_text(text, sizeof text, app_stopwatch_ms(app), true);
    wireless_row(ui, y, SETTING_STOPWATCH_TOGGLE, app->stopwatch_running ? "Stop" : "Start", text,
                 app->stopwatch_running ? COLOR_ACCENT : COLOR_TEXT);
    y += WIRELESS_ROW;
    wireless_row(ui, y, SETTING_STOPWATCH_RESET, "Reset", "", COLOR_TEXT_2);
    y += WIRELESS_ROW + 8;
    ui_section(ui, y, "System");
    y += SECTION_GAP;
    time_text(text, sizeof text, app->now, false);
    info_row(ui, y, "Uptime", text);
    y += INFO_ROW;
    BatteryState battery = device_battery();
    text_format(text, sizeof text, "%u mV", (unsigned)battery.millivolts);
    info_row(ui, y, "Battery", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "%u KB free", (unsigned)(library_name_memory_free() / 1024));
    info_row(ui, y, "Name memory", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "kanofw V%u", (unsigned)FIRMWARE_VERSION);
    info_row(ui, y, "Firmware", text);
    y += INFO_ROW + 8;
    info_row(ui, y, "Core 1", device_core1_status());
    y += INFO_ROW + 8;
    ui_section(ui, y, "Audio");
    y += SECTION_GAP;
    const AudioStats *audio = &app->diagnostics;
    if (audio->rate != 0) {
        text_format(text, sizeof text, "%u Hz, %u-bit", (unsigned)audio->rate, (unsigned)audio->bits);
    } else {
        text_format(text, sizeof text, "Idle");
    }
    info_row(ui, y, "Output", text);
    y += INFO_ROW;
    text_format(text, sizeof text, audio->core1 ? "%u%% core 1" : "%u%% (card %u%%)",
                (unsigned)audio->decode_percent, (unsigned)audio->card_percent);
    info_row(ui, y, "Decode load", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "%u MHz", (unsigned)audio->cpu_mhz);
    info_row(ui, y, "CPU", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "%u ms (%s)", (unsigned)app->gap_worst_ms,
                app->gap_worst_region != NULL ? app->gap_worst_region : "-");
    info_row(ui, y, "Longest gap", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "%u / %u", (unsigned)audio->buffer_dropouts,
                (unsigned)audio->fifo_dropouts);
    info_row(ui, y, "Dropouts", text);
    bottom_padding(ui, y + INFO_ROW + 8);
}

static void build_settings(Ui *ui)
{
    int y = 8;
    brightness_row(ui, y);
    y += SETTING_ROW + 6;
    wireless_row(ui, y, SETTING_EQ_OPEN, "Equalizer", ui->app->eq.on ? "On" : "Off",
                 ui->app->eq.on ? COLOR_ACCENT : COLOR_TEXT_2);
    y += WIRELESS_ROW + 6;
    bluetooth_settings_row(ui, y);
    y += WIRELESS_ROW + 6;
    usb_row(ui, y, SETTING_USB, "USB file transfer", "Plug into a computer, then tap");
    y += USB_ROW + 4;
    usb_row(ui, y, SETTING_USB_DAC, "USB DAC", "Play the computer's sound here");
    y += USB_ROW + 4;
    wireless_row(ui, y, SETTING_ACCENT, "Accent colour", ui_accent_name(ui->app->accent),
                 COLOR_ACCENT);
    y += WIRELESS_ROW + 6;
    static const char *const START_NAMES[START_SCREENS] = {"Home", "Explore", "Library",
                                                           "Now Playing"};
    static const char *const REPLAY_NAMES[REPLAY_MODES] = {"Off", "Track", "Album"};
    wireless_row(ui, y, SETTING_REPLAY_GAIN, "Volume levelling", REPLAY_NAMES[ui->app->replay_mode],
                 ui->app->replay_mode != 0 ? COLOR_TEXT : COLOR_TEXT_2);
    y += WIRELESS_ROW + 6;
    wireless_row(ui, y, SETTING_GAIN, "Headphone gain", ui->app->high_gain ? "High" : "Low",
                 ui->app->high_gain ? COLOR_TEXT : COLOR_TEXT_2);
    y += WIRELESS_ROW + 6;
    wireless_row(ui, y, SETTING_SWAP_OK, "OK double press",
                 ui->app->swap_ok ? "Now Playing" : "Back", COLOR_TEXT);
    y += WIRELESS_ROW + 6;
    wireless_row(ui, y, SETTING_HOLD_SKIPS, "Hold volume keys",
                 ui->app->hold_skips ? "Skip song" : "Volume", COLOR_TEXT);
    y += WIRELESS_ROW + 6;
    static const char *const WHEEL_NAMES[WHEEL_SPEEDS] = {"Normal", "Slow", "Fast"};
    wireless_row(ui, y, SETTING_WHEEL_SPEED, "Wheel speed", WHEEL_NAMES[ui->app->wheel_speed],
                 COLOR_TEXT);
    y += WIRELESS_ROW + 6;
    wireless_row(ui, y, SETTING_START_SCREEN, "Open on", START_NAMES[ui->app->start_screen],
                 COLOR_TEXT);
    y += WIRELESS_ROW + 6;
    wireless_row(ui, y, SETTING_DIAGNOSTICS_OPEN, "Diagnostics and stopwatch", "", COLOR_TEXT_2);
    y += WIRELESS_ROW + 6;
    wireless_row(ui, y, SETTING_RESCAN, "Rescan SD card", "", COLOR_TEXT_2);
    y += WIRELESS_ROW + 8;
    y = power_rows(ui, y);
    ui_section(ui, y, "Battery");
    y += SECTION_GAP;
    BatteryState battery = device_battery();
    char text[32];
    if (battery.known) {
        text_format(text, sizeof text, "%u%%", (unsigned)battery.percent);
    } else {
        text_format(text, sizeof text, "Measuring");
    }
    info_row(ui, y, "Level", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "%u.%02u V", (unsigned)(battery.millivolts / 1000),
                (unsigned)(battery.millivolts % 1000 / 10));
    info_row(ui, y, "Voltage", text);
    y += INFO_ROW;
    info_row(ui, y, "Power",
             battery.charging ? "Charging" : battery.usb_power ? "USB, not charging" : "Battery");
    y += INFO_ROW + 8;
    ui_section(ui, y, "Library");
    y += SECTION_GAP;
    text_format(text, sizeof text, "%u", (unsigned)library_track_count());
    info_row(ui, y, "Songs", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "%u", (unsigned)library_album_count());
    info_row(ui, y, "Albums", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "%u", (unsigned)library_artist_count());
    info_row(ui, y, "Artists", text);
    y += INFO_ROW;
    text_format(text, sizeof text, "%u KB free", (unsigned)(library_name_memory_free() / 1024));
    info_row(ui, y, "Name memory", text);
    y += INFO_ROW + 8;
    ui_section(ui, y, "About");
    y += SECTION_GAP;
    text_format(text, sizeof text, "kanofw V%u", (unsigned)FIRMWARE_VERSION);
    info_row(ui, y, "Firmware", text);
    bottom_padding(ui, y + INFO_ROW);
}

void screen_build(Ui *ui)
{
    switch (ui->view->kind) {
    case VIEW_HOME:
        build_home(ui);
        break;
    case VIEW_EXPLORE:
        build_explore(ui);
        break;
    case VIEW_LIBRARY:
        build_library(ui);
        break;
    case VIEW_ALBUM:
        build_album(ui);
        break;
    case VIEW_ARTIST:
        build_artist(ui);
        break;
    case VIEW_TRACKS:
        build_tracks(ui);
        break;
    case VIEW_SETTINGS:
        build_settings(ui);
        break;
    case VIEW_BLUETOOTH:
        build_bluetooth(ui);
        break;
    case VIEW_EQ:
        build_eq(ui);
        break;
    case VIEW_DIAGNOSTICS:
        build_diagnostics(ui);
        break;
    default:
        break;
    }
}
