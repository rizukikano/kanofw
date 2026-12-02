#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app.h"
#include "gfx.h"
#include "library.h"

#define COLOR_BG RGB565(0x03, 0x03, 0x03)
#define COLOR_SURFACE RGB565(0x21, 0x21, 0x21)
#define COLOR_SURFACE_HIGH RGB565(0x33, 0x33, 0x33)
#define COLOR_CHIP RGB565(0x27, 0x27, 0x27)
#define COLOR_ROW_FOCUS RGB565(0x2C, 0x2C, 0x2C)
#define COLOR_TEXT 0xFFFFu
#define COLOR_TEXT_2 RGB565(0xAA, 0xAA, 0xAA)
#define COLOR_TEXT_3 RGB565(0x71, 0x71, 0x71)
#define COLOR_ACCENT ui_accent()
#define COLOR_TRACK RGB565(0x4D, 0x4D, 0x4D)
#define COLOR_BLACK 0x0000u

enum {
    SCREEN_W = 240,
    SCREEN_H = 320,
    HEADER_H = 44,
    NAV_H = 46,
    NAV_Y = SCREEN_H - NAV_H,
    MINI_H = 52,
    MINI_Y = NAV_Y - MINI_H,
    UI_MAX_ITEMS = 1100,
    UI_MAX_LIST = 512,
    MARGIN = 12,
    FOCUS_MARGIN = 16,
    TAIL_SCROLL_STEP = 40,
    ACCENT_CHOICES = 7,
    START_SCREENS = 4,
    DIAGNOSTICS_REFRESH_MS = 250
};

typedef enum ItemKind {
    ITEM_ACTION,
    ITEM_ALBUM,
    ITEM_ARTIST,
    ITEM_TRACK,
    ITEM_GENRE,
    ITEM_CONTROL,
    ITEM_SETTING,
    ITEM_PLAYLIST
} ItemKind;

typedef enum Action {
    ACTION_SHUFFLE_ALL,
    ACTION_OPEN_LIKED,
    ACTION_OPEN_HISTORY,
    ACTION_LIBRARY_ALBUMS,
    ACTION_LIBRARY_ARTISTS,
    ACTION_LIBRARY_SONGS,
    ACTION_LIBRARY_PLAYLISTS,
    ACTION_PLAY_VIEW,
    ACTION_SHUFFLE_VIEW,
    ACTION_GO_ALBUMS,
    ACTION_GO_ARTISTS,
    ACTION_LIKE_ALBUM
} Action;

typedef enum Setting {
    SETTING_BRIGHTNESS,
    SETTING_EQ_OPEN,
    SETTING_EQ_POWER,
    SETTING_EQ_RESET,
    SETTING_EQ_PRESET,
    SETTING_EQ_SAVE,
    SETTING_EQ_SAVE_LAST = SETTING_EQ_SAVE + SAVE_PRESETS - 1,
    SETTING_USB,
    SETTING_USB_DAC,
    SETTING_BT_OPEN,
    SETTING_BT_POWER,
    SETTING_BT_SCAN,
    SETTING_SCREEN_TIMEOUT,
    SETTING_SLEEP_TIMER,
    SETTING_AUTO_OFF,
    SETTING_UNPLUG_PAUSE,
    SETTING_ACCENT,
    SETTING_START_SCREEN,
    SETTING_DIAGNOSTICS_OPEN,
    SETTING_RESCAN,
    SETTING_STOPWATCH_TOGGLE,
    SETTING_STOPWATCH_RESET,
    SETTING_REPLAY_GAIN,
    SETTING_GAIN,
    SETTING_SWAP_OK,
    SETTING_HOLD_SKIPS,
    SETTING_WHEEL_SPEED,
    SETTING_BT_DEVICE = 100,
    SETTING_EQ_BAND = 200
} Setting;

typedef enum Control {
    CONTROL_LIKE,
    CONTROL_PROGRESS,
    CONTROL_SHUFFLE,
    CONTROL_PREVIOUS,
    CONTROL_PLAY,
    CONTROL_NEXT,
    CONTROL_REPEAT,
    CONTROL_QUEUE,
    CONTROL_COUNT
} Control;

typedef struct ItemRect {
    int y;
    int16_t x;
    int16_t w;
    int16_t h;
} ItemRect;

typedef struct Item {
    ItemRect rect;
    int8_t shelf;
    uint8_t kind;
    int16_t value;
} Item;

typedef struct Ui {
    App *app;
    const View *view;
    Canvas *canvas;
    Rect viewport;
    int count;
    int content_height;
    Item items[UI_MAX_ITEMS];
} Ui;

typedef struct TrackList {
    uint16_t tracks[UI_MAX_LIST];
    int count;
} TrackList;

View *app_view(App *app);
bool app_has_player(const App *app);
bool app_is_liked(const App *app, int track);
bool app_album_liked(const App *app, int album);
int app_current_track(const App *app);
bool app_root_view(const View *view);
Rect app_viewport(const App *app);
void app_view_tracks(const App *app, const View *view, TrackList *list);
const char *app_view_title(const App *app, const View *view);

bool ui_item(Ui *ui, Rect rect, int shelf, ItemKind kind, int value, Rect *screen, bool *focused);
bool ui_deco(Ui *ui, Rect rect, int shelf, Rect *screen);

void ui_cover(Canvas *canvas, Rect rect, int radius, int album);
void ui_avatar(Canvas *canvas, int center_x, int center_y, int radius, int artist);
void ui_section(Ui *ui, int y, const char *title);
int ui_chip(Ui *ui, int x, int y, const char *label, bool selected, int action);
void ui_album_card(Ui *ui, int x, int y, int size, int album, int shelf);
void ui_artist_card(Ui *ui, int x, int y, int artist, int shelf);
void ui_track_row(Ui *ui, int y, int list_index, int track, bool numbered);
void ui_pill(Ui *ui, Rect rect, const char *label, const Icon *icon, bool primary, int action);
void ui_tile(Ui *ui, Rect rect, const char *label, uint16_t stripe, ItemKind kind, int value);
void ui_empty(Ui *ui, int y, const char *title, const char *hint);

void screen_build(Ui *ui);
void player_build(Ui *ui);

void chrome_header(App *app, Canvas *canvas);
void chrome_mini_player(App *app, Canvas *canvas);
void chrome_nav(App *app, Canvas *canvas);
void chrome_overlays(App *app, Canvas *canvas);
int chrome_battery(Canvas *canvas);
void lock_draw(App *app, Canvas *canvas);
void format_time(char *out, uint32_t seconds);
uint16_t ui_accent(void);
void ui_set_accent(int choice);
const char *ui_accent_name(int choice);
int app_eq_preset(const App *app);
const char *app_eq_preset_name(const App *app, int preset);
uint32_t app_stopwatch_ms(const App *app);
