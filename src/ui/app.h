#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "audio.h"
#include "gfx.h"
#include "power_policy.h"
#include "replay_gain.h"
#include "eq_tables.h"
#include "queue.h"
#include "save_file.h"

enum {
    APP_SHELVES = 4,
    APP_VIEW_DEPTH = 6,
    APP_HISTORY = SAVE_HISTORY,
    APP_MAX_TRACKS = 8192,
    APP_MAX_ALBUMS = 1024,
    APP_VOLUME_MAX = 30,
    APP_TOAST_LENGTH = 48,
    WHEEL_SPEEDS = 3,
    BATTERY_STYLES = 4
};

typedef enum AppUsb {
    APP_USB_NONE,
    APP_USB_STORAGE,
    APP_USB_DAC,
    APP_RESCAN
} AppUsb;

typedef enum AppKey {
    APP_KEY_WHEEL,
    APP_KEY_SELECT,
    APP_KEY_BACK,
    APP_KEY_HOLD,
    APP_KEY_VOLUME,
    APP_KEY_VOLUME_HOLD
} AppKey;

typedef enum ViewKind {
    VIEW_HOME,
    VIEW_SONGS,
    VIEW_PLAYLISTS,
    VIEW_ALBUM,
    VIEW_ARTIST,
    VIEW_TRACKS,
    VIEW_SETTINGS,
    VIEW_BLUETOOTH,
    VIEW_EQ,
    VIEW_DIAGNOSTICS,
    VIEW_PLAYER_MENU,
    VIEW_PLAYER
} ViewKind;

typedef enum HomeCategory {
    HOME_ALBUMS,
    HOME_ARTISTS,
    HOME_GENRES,
    HOME_RECENT,
    HOME_FAVORITES,
    HOME_CATEGORIES
} HomeCategory;

typedef enum TrackSource {
    SOURCE_ALL,
    SOURCE_LIKED,
    SOURCE_HISTORY,
    SOURCE_GENRE,
    SOURCE_QUEUE,
    SOURCE_PLAYLIST
} TrackSource;

typedef struct View {
    uint8_t kind;
    int16_t arg;
    int16_t focus;
    int scroll_y;
    int target_y;
    int16_t shelf_x[APP_SHELVES];
    int16_t shelf_target[APP_SHELVES];
} View;

typedef struct Player {
    Queue queue;
    bool playing;
    uint32_t position_ms;
    uint8_t volume;
    char source[40];
} Player;

typedef struct App {
    View views[APP_VIEW_DEPTH];
    int depth;
    int tab;
    bool nav_focused;
    int nav_focus;
    int home_category;
    bool adjusting;
    uint8_t brightness;
    EqSettings eq;
    uint8_t eq_field;
    uint8_t eq_band;
    uint8_t eq_slots[SAVE_PRESETS][2][SAVE_PRESET_BYTES];
    Player player;
    uint8_t liked[APP_MAX_TRACKS / 8];
    uint8_t liked_albums[APP_MAX_ALBUMS / 8];
    uint16_t history[APP_HISTORY];
    int history_count;
    uint32_t now;
    uint32_t volume_until;
    uint32_t toast_until;
    char toast[APP_TOAST_LENGTH];
    uint32_t shown_second;
    uint32_t wireless_seen;
    bool dirty;
    bool save_wanted;
    bool resume_pending;
    uint8_t usb_requested;
    bool locked;
    bool power_off_wanted;
    bool pause_on_unplug;
    uint8_t screen_timeout;
    uint8_t auto_off;
    uint8_t sleep_timer;
    uint8_t sleep_minutes;
    uint8_t accent;
    uint8_t start_screen;
    bool stopwatch_running;
    uint32_t stopwatch_start;
    uint32_t stopwatch_elapsed;
    uint32_t diagnostics_at;
    AudioStats diagnostics;
    uint32_t gap_worst_ms;
    const char *gap_worst_region;
    uint8_t replay_mode;
    uint8_t high_gain;
    uint8_t wheel_speed;
    uint8_t battery_style;
    uint32_t sleep_deadline;
    int8_t unlock_steps;
    bool fast_spin;
    bool unlock_settling;
    bool picking;
    int16_t pick_key;
    char letter[5];
    int16_t spin_clicks;
    uint32_t spin_started;
    uint32_t spin_at;
    uint32_t unlock_started;
    bool scrubbing;
    int16_t scrub_steps;
    uint32_t scrub_from;
    uint32_t scrub_at;
} App;

void app_init(App *app, uint32_t now_ms);
void app_key(App *app, AppKey key, int amount);
void app_tick(App *app, uint32_t now_ms);
bool app_wants_frame(const App *app);
void app_draw(App *app, Canvas *canvas);
void app_frame_done(App *app);
bool app_take_save_request(App *app);
void app_notify(App *app, const char *text);
int app_take_usb_request(App *app);
bool app_volume_holds(const App *app);
uint32_t app_scrub_target(const App *app);
bool app_take_power_off(App *app);
void app_set_playing(App *app, bool playing);
void app_lock(App *app);
int app_unlock_progress(const App *app);
void app_export(const App *app, SavedImage *image);
void app_import(App *app, const SavedImage *image);
