#include "format.h"
#include <string.h>

#include "audio.h"
#include "device.h"
#include "eq.h"
#include "wireless.h"
#include "ui.h"

enum {
    VOLUME_SHOW_MS = 1500,
    TOAST_SHOW_MS = 2000,
    RESTART_THRESHOLD_MS = 3000,
    SCRUB_STEP_MS = 5000,
    SCRUB_COMMIT_MS = 800,
    SCROLL_EASE = 3
};

static Ui shared_ui;
static uint16_t list_storage[UI_MAX_LIST];

View *app_view(App *app)
{
    return &app->views[app->depth - 1];
}

static const View *top_view(const App *app)
{
    return &app->views[app->depth - 1];
}

int app_current_track(const App *app)
{
    return queue_current(&app->player.queue);
}

bool app_has_player(const App *app)
{
    return app_current_track(app) >= 0;
}

bool app_is_liked(const App *app, int track)
{
    return track >= 0 && track < APP_MAX_TRACKS && (app->liked[track / 8] >> (track % 8) & 1u);
}

bool app_root_view(const View *view)
{
    return view->kind <= VIEW_PLAYLISTS || view->kind == VIEW_SETTINGS;
}

Rect app_viewport(const App *app)
{
    const View *view = top_view(app);
    if (view->kind == VIEW_PLAYER) {
        return (Rect){0, 0, SCREEN_W, SCREEN_H};
    }
    int bottom = SCREEN_H - (app_root_view(view) ? NAV_H : 0);
    return (Rect){0, HEADER_H, SCREEN_W, bottom - HEADER_H};
}

static void add_track(TrackList *list, int track)
{
    if (list->count < UI_MAX_LIST) {
        list->tracks[list->count++] = (uint16_t)track;
    }
}

static bool track_matches(const App *app, const View *view, int track)
{
    switch (view->kind) {
    case VIEW_SONGS:
        return true;
    case VIEW_ALBUM:
        return library_track(track).album == view->arg;
    case VIEW_ARTIST:
        return library_album(library_track(track).album).artist == view->arg;
    case VIEW_PLAYER_MENU:
        return library_track(track).album == view->arg;
    case VIEW_TRACKS:
        switch (view->arg & 0xF) {
        case SOURCE_LIKED:
            return app_is_liked(app, track);
        case SOURCE_GENRE:
            return library_album(library_track(track).album).genre == view->arg >> 4;
        default:
            return true;
        }
    default:
        return false;
    }
}

void app_view_tracks(const App *app, const View *view, TrackList *list)
{
    list->tracks = list_storage;
    list->count = 0;
    int total = library_track_count();
    if (view->kind == VIEW_HOME && app->home_category == HOME_FAVORITES) {
        for (int track = 0; track < total; track++) {
            if (app_is_liked(app, track)) {
                add_track(list, track);
            }
        }
        return;
    }
    if (view->kind == VIEW_HOME && app->home_category != HOME_RECENT) {
        return;
    }
    if (view->kind == VIEW_TRACKS && (view->arg & 0xF) == SOURCE_QUEUE) {
        const Queue *queue = &app->player.queue;
        for (int position = queue->position; position < queue->count; position++) {
            add_track(list, queue->order[position]);
        }
        return;
    }
    if (view->kind == VIEW_TRACKS && (view->arg & 0xF) == SOURCE_PLAYLIST) {
        int playlist = view->arg >> 4;
        int size = library_playlist_size(playlist);
        for (int position = 0; position < size; position++) {
            int track = library_playlist_track(playlist, position);
            if (track >= 0) {
                add_track(list, track);
            }
        }
        return;
    }
    if (view->kind == VIEW_HOME ||
        (view->kind == VIEW_TRACKS && (view->arg & 0xF) == SOURCE_HISTORY)) {
        for (int index = 0; index < app->history_count; index++) {
            add_track(list, app->history[index]);
        }
        return;
    }
    for (int track = 0; track < total; track++) {
        if (track_matches(app, view, track)) {
            add_track(list, track);
        }
    }
}

const char *app_view_title(const App *app, const View *view)
{
    (void)app;
    switch (view->kind) {
    case VIEW_HOME:
        return "Home";
    case VIEW_SONGS:
        return "All songs";
    case VIEW_PLAYLISTS:
        return "Playlist";
    case VIEW_ALBUM:
        return library_album(view->arg).title;
    case VIEW_ARTIST:
        return library_artist(view->arg);
    case VIEW_SETTINGS:
        return "Settings";
    case VIEW_BLUETOOTH:
        return "Bluetooth";
    case VIEW_EQ:
        return "Equalizer";
    case VIEW_DIAGNOSTICS:
        return "Diagnostics";
    case VIEW_PLAYER_MENU:
        return "Now playing";
    case VIEW_TRACKS:
        switch (view->arg & 0xF) {
        case SOURCE_LIKED:
            return "Liked songs";
        case SOURCE_HISTORY:
            return "History";
        case SOURCE_QUEUE:
            return "Up next";
        case SOURCE_PLAYLIST:
            return library_playlist_name(view->arg >> 4);
        case SOURCE_GENRE:
            return library_genre(view->arg >> 4);
        default:
            return "Songs";
        }
    default:
        return "Now playing";
    }
}

const char *app_category_name(int category)
{
    static const char *const NAMES[HOME_CATEGORIES] = {"Albums", "Artists", "Genres",
                                                       "Recently played", "Favorites"};
    return NAMES[category];
}

static void layout(App *app, Ui *ui, Canvas *canvas)
{
    ui->app = app;
    ui->view = top_view(app);
    ui->canvas = canvas;
    ui->viewport = app_viewport(app);
    ui->count = 0;
    ui->content_height = 0;
    if (ui->view->kind == VIEW_PLAYER) {
        player_build(ui);
    } else {
        screen_build(ui);
    }
}

static int clamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

static void follow_shelf(View *view, const Item *item)
{
    int16_t *target = &view->shelf_target[item->shelf];
    int left = item->rect.x - MARGIN;
    int right = item->rect.x + item->rect.w + MARGIN - SCREEN_W;
    if (left < *target) {
        *target = (int16_t)left;
    } else if (right > *target) {
        *target = (int16_t)right;
    }
    *target = (int16_t)(*target < 0 ? 0 : *target);
}

static void follow_focus(App *app)
{
    Ui *ui = &shared_ui;
    layout(app, ui, NULL);
    View *view = app_view(app);
    int past_end = view->focus - (ui->count - 1);
    view->focus = (int16_t)clamp(view->focus, 0, ui->count > 0 ? ui->count - 1 : 0);
    int max_scroll = ui->content_height - ui->viewport.h;
    max_scroll = max_scroll > 0 ? max_scroll : 0;
    if (ui->count == 0 || view->kind == VIEW_PLAYER) {
        view->target_y = clamp(view->target_y, 0, max_scroll);
        return;
    }
    if (past_end > 0) {
        view->target_y = clamp(view->target_y + past_end * TAIL_SCROLL_STEP, 0, max_scroll);
        return;
    }
    const Item *item = &ui->items[view->focus];
    int top = view->focus == 0 ? 0 : item->rect.y - FOCUS_MARGIN;
    int bottom = item->rect.y + item->rect.h + FOCUS_MARGIN;
    if (top < view->target_y) {
        view->target_y = top;
    } else if (bottom > view->target_y + ui->viewport.h) {
        view->target_y = bottom - ui->viewport.h;
    }
    view->target_y = clamp(view->target_y, 0, max_scroll);
    if (item->shelf >= 0) {
        follow_shelf(view, item);
    }
}

static void reset_view(View *view, ViewKind kind, int arg)
{
    memset(view, 0, sizeof *view);
    view->kind = (uint8_t)kind;
    view->arg = (int16_t)arg;
}

static void show_toast(App *app, const char *text)
{
    text_format(app->toast, sizeof app->toast, "%s", text);
    app->toast_until = app->now + TOAST_SHOW_MS;
}

static void push_view(App *app, ViewKind kind, int arg)
{
    if (app->depth >= APP_VIEW_DEPTH) {
        app->depth = APP_VIEW_DEPTH - 1;
    }
    reset_view(&app->views[app->depth++], kind, arg);
    app->nav_focused = false;
    follow_focus(app);
}

static void pop_view(App *app)
{
    if (app->depth > 1) {
        app->depth--;
    }
    app->adjusting = false;
    app->eq_field = 0;
    follow_focus(app);
}

static void switch_tab(App *app, int tab)
{
    app->tab = tab;
    app->depth = 1;
    reset_view(&app->views[0], tab < 3 ? (ViewKind)(VIEW_HOME + tab) : VIEW_SETTINGS, 0);
    app->nav_focused = false;
    follow_focus(app);
}

static void remember(App *app, int track)
{
    int found = app->history_count;
    for (int index = 0; index < app->history_count; index++) {
        if (app->history[index] == track) {
            found = index;
            break;
        }
    }
    if (found == app->history_count && app->history_count < APP_HISTORY) {
        app->history_count++;
    }
    for (int index = found < APP_HISTORY ? found : APP_HISTORY - 1; index > 0; index--) {
        app->history[index] = app->history[index - 1];
    }
    app->history[0] = (uint16_t)track;
}

static void show_toast(App *app, const char *text);

enum {
    SKIP_TRIES = 12
};

static bool start_track(App *app, bool skip_unplayable)
{
    Player *player = &app->player;
    for (int attempt = 0; attempt < SKIP_TRIES; attempt++) {
        int track = app_current_track(app);
        player->position_ms = 0;
        app->scrubbing = false;
        app->resume_pending = false;
        app->save_wanted = true;
        audio_set_volume(player->volume);
        if (audio_play_track(track, 0)) {
            remember(app, track);
            return true;
        }
        if (!skip_unplayable || !queue_skip_next(&player->queue)) {
            break;
        }
    }
    player->playing = false;
    show_toast(app, "This file can't be played yet");
    return false;
}

static void play_list(App *app, const TrackList *list, int start, bool shuffle, const char *source)
{
    if (list->count == 0) {
        return;
    }
    queue_set(&app->player.queue, list->tracks, list->count, start, shuffle);
    text_format(app->player.source, sizeof app->player.source, "%s", source);
    app->player.playing = true;
    start_track(app, true);
    follow_focus(app);
}

static const char *source_name(App *app, const View *view)
{
    if (view->kind == VIEW_HOME) {
        return app_category_name(app->home_category);
    }
    if (view->kind == VIEW_PLAYER_MENU) {
        return library_album(view->arg).title;
    }
    return app_view_title(app, view);
}

static void play_view(App *app, int start, bool shuffle)
{
    TrackList list;
    View *view = app_view(app);
    app_view_tracks(app, view, &list);
    play_list(app, &list, start, shuffle, source_name(app, view));
}

static void shuffle_everything(App *app)
{
    TrackList list = {list_storage, 0};
    int total = library_track_count();
    int picks = total < UI_MAX_LIST ? total : UI_MAX_LIST;
    int phase = picks > 0 ? (int)(app->now % (uint32_t)(total / picks)) : 0;
    for (int pick = 0; pick < picks; pick++) {
        add_track(&list, (int)((int64_t)pick * total / picks) + phase);
    }
    play_list(app, &list, -1, true, "All songs");
}

enum {
    ALBUM_LIKE_FLAG = 0x80000000u
};

bool app_album_liked(const App *app, int album)
{
    return album >= 0 && album < APP_MAX_ALBUMS &&
           (app->liked_albums[album / 8] >> (album % 8) & 1u);
}

static void toggle_album_like(App *app, int album)
{
    if (album < 0 || album >= APP_MAX_ALBUMS) {
        return;
    }
    app->liked_albums[album / 8] ^= (uint8_t)(1u << (album % 8));
    app->save_wanted = true;
    show_toast(app, app_album_liked(app, album) ? "Added to liked albums"
                                                : "Removed from liked albums");
}

static void toggle_like(App *app, int track)
{
    if (track < 0 || track >= APP_MAX_TRACKS) {
        return;
    }
    app->liked[track / 8] ^= (uint8_t)(1u << (track % 8));
    app->save_wanted = true;
    show_toast(app, app_is_liked(app, track) ? "Added to Liked songs" : "Removed from Liked songs");
}

static void do_control(App *app, Control control);

static void do_action(App *app, Action action)
{
    switch (action) {
    case ACTION_SHUFFLE_ALL:
        shuffle_everything(app);
        break;
    case ACTION_SHUFFLE_VIEW:
        play_view(app, -1, true);
        break;
    case ACTION_LIKE_ALBUM:
        toggle_album_like(app, app_view(app)->arg);
        break;
    case ACTION_TOGGLE_LIKE:
        do_control(app, CONTROL_LIKE);
        break;
    case ACTION_TOGGLE_SHUFFLE:
        do_control(app, CONTROL_SHUFFLE);
        break;
    case ACTION_CYCLE_REPEAT:
        do_control(app, CONTROL_REPEAT);
        break;
    case ACTION_OPEN_QUEUE:
        push_view(app, VIEW_TRACKS, SOURCE_QUEUE);
        break;
    case ACTION_NEXT_CATEGORY:
        app->home_category = (app->home_category + 1) % HOME_CATEGORIES;
        follow_focus(app);
        break;
    }
}

static void skip_previous(Player *player, App *app)
{
    if (player->position_ms > RESTART_THRESHOLD_MS || !queue_skip_previous(&player->queue)) {
        player->position_ms = 0;
        audio_seek_ms(0);
        return;
    }
    player->playing = true;
    start_track(app, false);
}

static void skip_next(App *app)
{
    if (queue_skip_next(&app->player.queue)) {
        app->player.playing = true;
        start_track(app, true);
    } else {
        app->player.playing = false;
        app->player.position_ms = 0;
        app->scrubbing = false;
    }
}

static void resume_saved_track(App *app)
{
    uint32_t position = app->player.position_ms;
    if (start_track(app, false)) {
        audio_seek_ms(position);
        app->player.position_ms = position;
    }
}

static const char *repeat_label(RepeatMode mode)
{
    return mode == REPEAT_ALL ? "Repeat all" : mode == REPEAT_ONE ? "Repeat one" : "Repeat off";
}

static void do_control(App *app, Control control)
{
    Player *player = &app->player;
    switch (control) {
    case CONTROL_LIKE:
        toggle_like(app, app_current_track(app));
        break;
    case CONTROL_SHUFFLE:
        queue_set_shuffle(&player->queue, !player->queue.shuffle);
        app->save_wanted = true;
        show_toast(app, player->queue.shuffle ? "Shuffle on" : "Shuffle off");
        break;
    case CONTROL_PREVIOUS:
        skip_previous(player, app);
        break;
    case CONTROL_PLAY:
        player->playing = !player->playing;
        app->save_wanted = true;
        if (player->playing && app->resume_pending) {
            resume_saved_track(app);
        } else {
            audio_set_paused(!player->playing);
        }
        break;
    case CONTROL_NEXT:
        skip_next(app);
        break;
    case CONTROL_REPEAT:
        queue_cycle_repeat(&player->queue);
        app->save_wanted = true;
        show_toast(app, repeat_label(player->queue.repeat));
        break;
    }
}

static bool focused_item(App *app, Item *item)
{
    Ui *ui = &shared_ui;
    layout(app, ui, NULL);
    int focus = app_view(app)->focus;
    if (focus < 0 || focus >= ui->count) {
        return false;
    }
    *item = ui->items[focus];
    return true;
}

enum {
    EQ_FIELDS = 4,
    EQ_FIELD_FREQUENCY = 1,
    EQ_FIELD_GAIN = 2,
    EQ_FIELD_Q = 3,
    EQ_SAVED_MARKER = 0xE5,
    POWER_SAVED_MARKER = 0x5A,
    HISTORY_SAVED_MARKER = 0x48
};

static void eq_changed(App *app)
{
    audio_set_eq(&app->eq);
    app->save_wanted = true;
}

enum {
    PRESET_CUSTOM = -1,
    PRESET_COUNT = EQ_BUILTINS + SAVE_PRESETS,
    SLOT_MARKER = 0xA7
};

static void bands_from(EqBand *bands, const uint8_t *low, const uint8_t *high, bool has_high)
{
    EqSettings defaults = eq_defaults();
    for (int band = 0; band < EQ_BANDS; band++) {
        bands[band] = defaults.bands[band];
    }
    for (int index = 0; index < SAVE_LOW_BANDS; index++) {
        const uint8_t *entry = low + index * 3;
        int band = has_high || index < SAVE_LOW_BANDS - 1 ? index : EQ_BANDS - 1;
        bands[band] = (EqBand){entry[0], (int8_t)entry[1], entry[2]};
    }
    for (int index = 0; has_high && index < EQ_BANDS - SAVE_LOW_BANDS; index++) {
        const uint8_t *entry = high + index * 3;
        bands[SAVE_LOW_BANDS + index] = (EqBand){entry[0], (int8_t)entry[1], entry[2]};
    }
}

static void bands_to(const EqBand *bands, uint8_t *low, uint8_t *high)
{
    for (int band = 0; band < EQ_BANDS; band++) {
        uint8_t *entry = band < SAVE_LOW_BANDS ? low + band * 3 : high + (band - SAVE_LOW_BANDS) * 3;
        entry[0] = bands[band].frequency;
        entry[1] = (uint8_t)bands[band].gain;
        entry[2] = bands[band].q;
    }
}

static bool preset_curve(const App *app, int preset, EqSettings *out)
{
    if (preset < EQ_BUILTINS) {
        *out = eq_builtin(preset);
        return true;
    }
    const uint8_t *low = app->eq_slots[preset - EQ_BUILTINS][0];
    const uint8_t *high = app->eq_slots[preset - EQ_BUILTINS][1];
    if (low[0] != SLOT_MARKER) {
        return false;
    }
    *out = eq_defaults();
    bands_from(out->bands, low + 1, high + 1, high[0] == SLOT_MARKER);
    *out = eq_sanitized(*out);
    return true;
}

int app_eq_preset(const App *app)
{
    for (int preset = 0; preset < PRESET_COUNT; preset++) {
        EqSettings curve;
        if (preset_curve(app, preset, &curve) && eq_same_curve(&curve, &app->eq)) {
            return preset;
        }
    }
    return PRESET_CUSTOM;
}

const char *app_eq_preset_name(const App *app, int preset)
{
    static const char *const SLOT_NAMES[SAVE_PRESETS] = {"My preset 1", "My preset 2",
                                                         "My preset 3"};
    (void)app;
    if (preset < 0) {
        return "Custom";
    }
    return preset < EQ_BUILTINS ? eq_builtin_name(preset) : SLOT_NAMES[preset - EQ_BUILTINS];
}

static void next_eq_preset(App *app)
{
    int current = app_eq_preset(app);
    for (int step = 1; step <= PRESET_COUNT; step++) {
        int preset = (current + step + PRESET_COUNT) % PRESET_COUNT;
        EqSettings curve;
        if (preset_curve(app, preset, &curve)) {
            bool on = app->eq.on || preset != 0;
            int8_t preamp = app->eq.preamp;
            app->eq = curve;
            app->eq.on = on;
            app->eq.preamp = preamp;
            eq_changed(app);
            return;
        }
    }
}

static void save_eq_slot(App *app, int slot)
{
    uint8_t *low = app->eq_slots[slot][0];
    uint8_t *high = app->eq_slots[slot][1];
    low[0] = SLOT_MARKER;
    high[0] = SLOT_MARKER;
    bands_to(app->eq.bands, low + 1, high + 1);
    app->save_wanted = true;
    show_toast(app, "Saved to your preset");
}

static void adjust_eq(App *app, int steps)
{
    if (app->eq_band == EQ_BANDS) {
        app->eq.preamp = (int8_t)clamp(app->eq.preamp + steps, -EQ_MAX_PREAMP_CUT, 0);
        eq_changed(app);
        return;
    }
    EqBand *band = &app->eq.bands[app->eq_band % EQ_BANDS];
    if (app->eq_field == EQ_FIELD_FREQUENCY) {
        band->frequency = (uint8_t)clamp(band->frequency + steps, 0, EQ_FREQUENCY_COUNT - 1);
    } else if (app->eq_field == EQ_FIELD_GAIN) {
        band->gain = (int8_t)clamp(band->gain + steps, -EQ_MAX_GAIN, EQ_MAX_GAIN);
    } else {
        band->q = (uint8_t)clamp(band->q + steps, 0, EQ_Q_COUNT - 1);
    }
    eq_changed(app);
}

static uint8_t next_choice(App *app, PowerChoice kind, int choice)
{
    app->save_wanted = true;
    return (uint8_t)((choice + 1) % power_choice_count(kind));
}

static bool showing_queue(const App *app)
{
    const View *view = &app->views[app->depth - 1];
    return view->kind == VIEW_TRACKS && (view->arg & 0xF) == SOURCE_QUEUE;
}

static void activate(App *app, const Item *item)
{
    switch (item->kind) {
    case ITEM_ACTION:
        do_action(app, (Action)item->value);
        break;
    case ITEM_ALBUM:
        push_view(app, VIEW_ALBUM, item->value);
        break;
    case ITEM_ARTIST:
        push_view(app, VIEW_ARTIST, item->value);
        break;
    case ITEM_PLAYLIST:
        push_view(app, VIEW_TRACKS, SOURCE_PLAYLIST | item->value << 4);
        break;
    case ITEM_GENRE:
        push_view(app, VIEW_TRACKS, SOURCE_GENRE | item->value << 4);
        break;
    case ITEM_TRACK:
        if (showing_queue(app)) {
            Queue *queue = &app->player.queue;
            if (item->value > 0 && queue_jump(queue, queue->position + item->value)) {
                app->player.playing = start_track(app, true);
                app_view(app)->focus = 0;
                follow_focus(app);
            }
        } else {
            play_view(app, item->value, false);
        }
        break;
    case ITEM_SETTING:
        if (item->value >= SETTING_BT_DEVICE && item->value < SETTING_EQ_BAND) {
            wireless_choose(item->value - SETTING_BT_DEVICE);
        } else if (item->value == SETTING_BT_OPEN) {
            push_view(app, VIEW_BLUETOOTH, 0);
        } else if (item->value == SETTING_BT_POWER) {
            WirelessState state = wireless_state();
            wireless_set_power(state == WIRELESS_OFF || state == WIRELESS_NO_REPLY);
        } else if (item->value == SETTING_BT_SCAN) {
            wireless_scan();
        } else if (item->value == SETTING_USB || item->value == SETTING_USB_DAC) {
            app->usb_requested = item->value == SETTING_USB ? APP_USB_STORAGE : APP_USB_DAC;
        } else if (item->value == SETTING_RESCAN) {
            app->usb_requested = APP_RESCAN;
        } else if (item->value == SETTING_EQ_PREAMP) {
            app->eq_field = app->eq_band == EQ_BANDS && app->eq_field != 0 ? 0 : EQ_FIELD_GAIN;
            app->eq_band = EQ_BANDS;
        } else if (item->value >= SETTING_EQ_BAND) {
            int band = item->value - SETTING_EQ_BAND;
            app->eq_field = app->eq_band == band ? (uint8_t)((app->eq_field + 1) % EQ_FIELDS) : 1;
            app->eq_band = (uint8_t)band;
        } else if (item->value == SETTING_SCREEN_TIMEOUT) {
            app->screen_timeout = next_choice(app, POWER_SCREEN_TIMEOUT, app->screen_timeout);
        } else if (item->value == SETTING_AUTO_OFF) {
            app->auto_off = next_choice(app, POWER_AUTO_OFF, app->auto_off);
        } else if (item->value == SETTING_SLEEP_TIMER) {
            app->sleep_timer = next_choice(app, POWER_SLEEP_TIMER, app->sleep_timer);
            app->sleep_deadline = app->now + power_choice_ms(POWER_SLEEP_TIMER, app->sleep_timer);
            app->sleep_minutes = 0;
        } else if (item->value == SETTING_DIAGNOSTICS_OPEN) {
            push_view(app, VIEW_DIAGNOSTICS, 0);
            app->gap_worst_ms = 0;
            app->gap_worst_region = "-";
            app->diagnostics_at = app->now - DIAGNOSTICS_REFRESH_MS;
        } else if (item->value == SETTING_STOPWATCH_TOGGLE) {
            if (app->stopwatch_running) {
                app->stopwatch_elapsed += app->now - app->stopwatch_start;
            }
            app->stopwatch_start = app->now;
            app->stopwatch_running = !app->stopwatch_running;
        } else if (item->value == SETTING_STOPWATCH_RESET) {
            app->stopwatch_running = false;
            app->stopwatch_elapsed = 0;
        } else if (item->value == SETTING_REPLAY_GAIN) {
            app->replay_mode = (uint8_t)((app->replay_mode + 1) % REPLAY_MODES);
            audio_set_replay_mode(app->replay_mode);
            app->save_wanted = true;
        } else if (item->value == SETTING_BATTERY_STYLE) {
            app->battery_style = (uint8_t)((app->battery_style + 1) % BATTERY_STYLES);
            chrome_set_battery_style(app->battery_style);
            app->save_wanted = true;
        } else if (item->value == SETTING_WHEEL_SPEED) {
            app->wheel_speed = (uint8_t)((app->wheel_speed + 1) % WHEEL_SPEEDS);
            app->save_wanted = true;
        } else if (item->value == SETTING_GAIN) {
            app->high_gain = !app->high_gain;
            audio_set_high_gain(app->high_gain);
            app->save_wanted = true;
        } else if (item->value == SETTING_START_SCREEN) {
            app->start_screen = (uint8_t)((app->start_screen + 1) % START_SCREENS);
            app->save_wanted = true;
        } else if (item->value == SETTING_ACCENT) {
            app->accent = (uint8_t)((app->accent + 1) % ACCENT_CHOICES);
            ui_set_accent(app->accent);
            app->save_wanted = true;
        } else if (item->value == SETTING_UNPLUG_PAUSE) {
            app->pause_on_unplug = !app->pause_on_unplug;
            app->save_wanted = true;
        } else if (item->value == SETTING_EQ_OPEN) {
            push_view(app, VIEW_EQ, 0);
        } else if (item->value == SETTING_EQ_POWER) {
            app->eq.on = !app->eq.on;
            eq_changed(app);
        } else if (item->value == SETTING_EQ_PRESET) {
            next_eq_preset(app);
        } else if (item->value >= SETTING_EQ_SAVE && item->value <= SETTING_EQ_SAVE_LAST) {
            save_eq_slot(app, item->value - SETTING_EQ_SAVE);
        } else if (item->value == SETTING_EQ_RESET) {
            bool on = app->eq.on;
            app->eq = eq_defaults();
            app->eq.on = on;
            eq_changed(app);
        } else {
            app->adjusting = !app->adjusting;
        }
        break;
    default:
        break;
    }
}

static bool open_picker(App *app);
static void finish_pick(App *app, bool jump);

static void select_nav(App *app)
{
    switch_tab(app, app->nav_focus - 1);
}

static void on_select(App *app)
{
    if (app->picking) {
        finish_pick(app, true);
        return;
    }
    if (app_view(app)->kind == VIEW_PLAYER) {
        do_control(app, CONTROL_PLAY);
        return;
    }
    if (app->nav_focused) {
        select_nav(app);
        return;
    }
    Item item;
    if (focused_item(app, &item)) {
        activate(app, &item);
    }
}

static void on_back(App *app)
{
    if (app->picking) {
        finish_pick(app, false);
    } else if (app_view(app)->kind == VIEW_PLAYER) {
        push_view(app, VIEW_PLAYER_MENU, library_track(app_current_track(app)).album);
    } else if (app->eq_field != 0) {
        app->eq_field = 0;
    } else if (app->adjusting) {
        app->adjusting = false;
    } else if (app->depth > 1) {
        pop_view(app);
    } else if (!app->nav_focused && app_view(app)->kind == VIEW_HOME && app_view(app)->focus > 0) {
        app_view(app)->focus = 0;
        follow_focus(app);
    } else if (!app->nav_focused) {
        app->nav_focused = true;
        app->nav_focus = app->tab + 1;
    } else {
        app->nav_focused = false;
    }
}

static void on_hold(App *app)
{
    static const char *const ADDED[] = {"Queue is full", "Plays next", "Added to the end"};
    Item item;
    if (app->picking) {
        finish_pick(app, false);
        return;
    }
    if (open_picker(app)) {
        return;
    }
    if (showing_queue(app)) {
        Queue *queue = &app->player.queue;
        if (!app->nav_focused && focused_item(app, &item) && item.kind == ITEM_TRACK &&
            queue_remove(queue, queue->position + item.value)) {
            show_toast(app, "Removed from the queue");
            follow_focus(app);
        } else {
            pop_view(app);
        }
        return;
    }
    if (!app->nav_focused && app_has_player(app) && focused_item(app, &item) &&
        item.kind == ITEM_TRACK) {
        TrackList list;
        app_view_tracks(app, app_view(app), &list);
        if (item.value < list.count && list.tracks[item.value] != app_current_track(app)) {
            show_toast(app, ADDED[queue_add(&app->player.queue, list.tracks[item.value])]);
            return;
        }
    }
    if (app_view(app)->kind == VIEW_PLAYER || app_view(app)->kind == VIEW_PLAYER_MENU) {
        pop_view(app);
    } else if (app_has_player(app)) {
        push_view(app, VIEW_PLAYER, 0);
    }
}

uint32_t app_scrub_target(const App *app)
{
    int64_t duration = (int64_t)library_track(app_current_track(app)).seconds * 1000;
    int64_t position = (int64_t)app->scrub_from + (int64_t)app->scrub_steps * SCRUB_STEP_MS;
    position = position >= duration ? duration - 1 : position;
    return position < 0 ? 0 : (uint32_t)position;
}

/* The wheel on Now Playing moves a marker on the seek bar, and the song jumps there once the wheel
   has been still for SCRUB_COMMIT_MS. The first step only shows the marker, so a stray click does
   not seek, and turning back to where the marker started cancels the jump. */
static void scrub(App *app, int steps)
{
    if (!app->scrubbing) {
        app->scrubbing = true;
        app->scrub_from = app->player.position_ms;
        app->scrub_steps = 0;
        steps -= steps > 0 ? 1 : -1;
    }
    int limit = (int)(library_track(app_current_track(app)).seconds * 1000 / SCRUB_STEP_MS) + 1;
    app->scrub_steps = (int16_t)clamp(app->scrub_steps + steps, -limit, limit);
    app->scrub_at = app->now;
}

static void finish_scrub(App *app)
{
    if (!app->scrubbing || app->now - app->scrub_at < SCRUB_COMMIT_MS) {
        return;
    }
    app->scrubbing = false;
    if (app->scrub_steps != 0 && app_has_player(app)) {
        app->player.position_ms = app_scrub_target(app);
        audio_seek_ms(app->player.position_ms);
    }
    app->dirty = true;
}

enum {
    SPIN_GAP_MS = 300,
    SPIN_CLICKS = 10,
    SPIN_CLICKS_PER_SECOND = 12,
    PAGE_ROWS = 6,
    PICK_KEYS = 64,
    KEY_SYMBOL = '#',
    KEY_OTHER_SCRIPT = 0x100
};

static const char *sorted_name(const Item *item)
{
    const char *name = item->kind == ITEM_ALBUM ? library_album(item->value).title
                                                : library_artist(item->value);
    bool article = (name[0] == 'T' || name[0] == 't') && (name[1] == 'H' || name[1] == 'h') &&
                   (name[2] == 'E' || name[2] == 'e') && name[3] == ' ';
    return article ? name + 4 : name;
}

static int letter_key(const char *name)
{
    unsigned char first = (unsigned char)name[0];
    if (first >= 'a' && first <= 'z') {
        return first - 'a' + 'A';
    }
    if (first >= 'A' && first <= 'Z') {
        return first;
    }
    return first < 0x80 ? KEY_SYMBOL : KEY_OTHER_SCRIPT | first;
}

static bool names_item(const Item *item)
{
    return item->kind == ITEM_ALBUM || item->kind == ITEM_ARTIST;
}

static void show_letter(App *app, int key, const char *name)
{
    int length = 0;
    if (key < KEY_OTHER_SCRIPT) {
        app->letter[length++] = (char)key;
    } else {
        do {
            app->letter[length] = name[length];
            length++;
        } while (length < 4 && ((unsigned char)name[length] & 0xC0) == 0x80);
    }
    app->letter[length] = '\0';
}

static int first_with_key(const Ui *ui, int key)
{
    for (int index = 0; index < ui->count; index++) {
        if (names_item(&ui->items[index]) && letter_key(sorted_name(&ui->items[index])) == key) {
            return index;
        }
    }
    return -1;
}

static void move_pick(App *app, int steps)
{
    Ui *ui = &shared_ui;
    layout(app, ui, NULL);
    int keys[PICK_KEYS];
    int count = 0;
    int current = 0;
    for (int index = 0; index < ui->count && count < PICK_KEYS; index++) {
        if (!names_item(&ui->items[index])) {
            continue;
        }
        int key = letter_key(sorted_name(&ui->items[index]));
        bool seen = false;
        for (int known = 0; known < count; known++) {
            seen = seen || keys[known] == key;
        }
        if (!seen) {
            current = key == app->pick_key ? count : current;
            keys[count++] = key;
        }
    }
    if (count == 0) {
        app->picking = false;
        return;
    }
    int key = keys[clamp(current + steps, 0, count - 1)];
    app->pick_key = (int16_t)key;
    show_letter(app, key, sorted_name(&ui->items[first_with_key(ui, key)]));
}

static bool open_picker(App *app)
{
    View *view = app_view(app);
    bool names = app->home_category == HOME_ALBUMS || app->home_category == HOME_ARTISTS;
    if (app->nav_focused || view->kind != VIEW_HOME || view->focus != 0 || !names) {
        return false;
    }
    Item item;
    view->focus = 1;
    bool found = focused_item(app, &item) && names_item(&item);
    view->focus = 0;
    if (found) {
        app->picking = true;
        app->pick_key = (int16_t)letter_key(sorted_name(&item));
        move_pick(app, 0);
    }
    return found;
}

static void finish_pick(App *app, bool jump)
{
    app->picking = false;
    if (!jump) {
        return;
    }
    Ui *ui = &shared_ui;
    layout(app, ui, NULL);
    int target = first_with_key(ui, app->pick_key);
    if (target >= 0) {
        app_view(app)->focus = (int16_t)target;
        follow_focus(app);
    }
}

static bool spinning_fast(App *app, int steps)
{
    bool continues = app->now - app->spin_at < SPIN_GAP_MS &&
                     (steps > 0) == (app->spin_clicks > 0);
    if (!continues) {
        app->spin_clicks = 0;
        app->spin_started = app->now;
        app->fast_spin = false;
    }
    app->spin_at = app->now;
    app->spin_clicks = (int16_t)clamp(app->spin_clicks + steps, -1000, 1000);
    int clicks = app->spin_clicks < 0 ? -app->spin_clicks : app->spin_clicks;
    uint32_t elapsed = app->now - app->spin_started;
    app->fast_spin = app->fast_spin ||
                     (clicks >= SPIN_CLICKS &&
                      (uint32_t)clicks * 1000u >= SPIN_CLICKS_PER_SECOND * elapsed);
    return app->fast_spin;
}

static void change_volume(App *app, int amount)
{
    app->player.volume = (uint8_t)clamp(app->player.volume + amount, 0, APP_VOLUME_MAX);
    audio_set_volume(app->player.volume);
    app->save_wanted = true;
    app->volume_until = app->now + VOLUME_SHOW_MS;
}

static void on_wheel(App *app, int steps)
{
    if (app_view(app)->kind == VIEW_PLAYER) {
        if (app_has_player(app)) {
            scrub(app, steps);
        }
        return;
    }
    if (app->eq_field != 0) {
        adjust_eq(app, steps);
        return;
    }
    if (app->adjusting) {
        app->brightness = (uint8_t)clamp(app->brightness + steps, BRIGHTNESS_MIN, BRIGHTNESS_MAX);
        device_set_brightness(app->brightness);
        app->save_wanted = true;
        return;
    }
    if (app->nav_focused) {
        app->nav_focus = clamp(app->nav_focus + steps, 1, 4);
        return;
    }
    if (app->picking) {
        move_pick(app, steps);
        return;
    }
    View *view = app_view(app);
    view->focus = (int16_t)(view->focus + (spinning_fast(app, steps) ? steps * PAGE_ROWS : steps));
    follow_focus(app);
}

enum {
    UNLOCK_STEPS = 18,
    UNLOCK_IDLE_MS = 2500,
    UNLOCK_REST_MS = 400
};

void app_lock(App *app)
{
    app->locked = true;
    app->unlock_steps = 0;
    app->adjusting = false;
    app->eq_field = 0;
    app->dirty = true;
}

int app_unlock_progress(const App *app)
{
    return app->unlock_steps * 100 / UNLOCK_STEPS;
}

static void scroll_to_unlock(App *app, int steps)
{
    int moved = steps < 0 ? -steps : steps;
    app->unlock_steps = (int8_t)clamp(app->unlock_steps + moved, 0, UNLOCK_STEPS);
    app->unlock_started = app->now;
    if (app->unlock_steps >= UNLOCK_STEPS) {
        app->locked = false;
        app->unlock_steps = 0;
        app->unlock_settling = true;
    }
}

/* The wheel is usually still turning when the screen unlocks. Those clicks would seek the song or
   move the list, so the wheel is ignored until it has rested. */
static bool wheel_settling(App *app)
{
    if (!app->unlock_settling) {
        return false;
    }
    if (app->now - app->unlock_started >= UNLOCK_REST_MS) {
        app->unlock_settling = false;
        return false;
    }
    app->unlock_started = app->now;
    return true;
}

static bool locked_key(App *app, AppKey key, int amount)
{
    if (!app->locked || key == APP_KEY_VOLUME || key == APP_KEY_VOLUME_HOLD) {
        return false;
    }
    if (key == APP_KEY_WHEEL) {
        scroll_to_unlock(app, amount);
    } else if (key == APP_KEY_SELECT && app_has_player(app)) {
        do_control(app, CONTROL_PLAY);
    } else if (key == APP_KEY_BACK && app_has_player(app)) {
        skip_next(app);
    }
    return true;
}

void app_key(App *app, AppKey key, int amount)
{
    if (locked_key(app, key, amount)) {
        app->dirty = true;
        return;
    }
    if (key == APP_KEY_WHEEL && wheel_settling(app)) {
        return;
    }
    switch (key) {
    case APP_KEY_WHEEL:
        on_wheel(app, amount);
        break;
    case APP_KEY_SELECT:
        on_select(app);
        break;
    case APP_KEY_BACK:
        on_back(app);
        break;
    case APP_KEY_HOLD:
        on_hold(app);
        break;
    case APP_KEY_VOLUME_HOLD:
        if (app_has_player(app)) {
            do_control(app, amount > 0 ? CONTROL_PREVIOUS : CONTROL_NEXT);
        }
        break;
    case APP_KEY_VOLUME:
        change_volume(app, amount);
        break;
    }
    app->dirty = true;
}

void app_init(App *app, uint32_t now_ms)
{
    memset(app, 0, sizeof *app);
    app->depth = 1;
    reset_view(&app->views[0], VIEW_HOME, 0);
    queue_init(&app->player.queue, 0x2545F491u ^ now_ms);
    app->player.volume = 12;
    app->brightness = BRIGHTNESS_MAX;
    app->screen_timeout = SCREEN_TIMEOUT_DEFAULT;
    app->auto_off = AUTO_OFF_DEFAULT;
    app->pause_on_unplug = true;
    ui_set_accent(0);
    chrome_set_battery_style(0);
    app->eq = eq_defaults();
    app->now = now_ms;
    app->shown_second = UINT32_MAX;
    app->dirty = true;
}

/* With music loaded, a long press on a volume key skips a song on every screen. */
bool app_volume_holds(const App *app)
{
    return app_has_player(app);
}

int app_take_usb_request(App *app)
{
    int wanted = app->usb_requested;
    app->usb_requested = APP_USB_NONE;
    return wanted;
}

bool app_take_power_off(App *app)
{
    bool wanted = app->power_off_wanted;
    app->power_off_wanted = false;
    return wanted;
}

void app_set_playing(App *app, bool playing)
{
    if (app_has_player(app) && app->player.playing != playing) {
        do_control(app, CONTROL_PLAY);
        app->dirty = true;
    }
}

uint32_t app_stopwatch_ms(const App *app)
{
    return app->stopwatch_elapsed + (app->stopwatch_running ? app->now - app->stopwatch_start : 0);
}

void app_notify(App *app, const char *text)
{
    show_toast(app, text);
}

bool app_take_save_request(App *app)
{
    bool wanted = app->save_wanted;
    app->save_wanted = false;
    return wanted;
}

void app_export(const App *app, SavedImage *image)
{
    memset(image, 0, sizeof *image);
    image->volume = app->player.volume;
    image->repeat = (uint8_t)app->player.queue.repeat;
    image->shuffle = app->player.queue.shuffle ? 1 : 0;
    image->brightness = app->brightness;
    image->spare = app->accent;
    image->power_marker = POWER_SAVED_MARKER;
    image->start_screen = app->start_screen;
    image->replay_mode = app->replay_mode;
    image->high_gain = app->high_gain;
    image->buttons = (uint8_t)(app->wheel_speed << 2 | app->battery_style << 4);
    image->screen_timeout = app->screen_timeout;
    image->auto_off = app->auto_off;
    image->pause_on_unplug = app->pause_on_unplug ? 1 : 0;
    for (int slot = 0; slot < SAVE_PRESETS; slot++) {
        memcpy(image->presets[slot], app->eq_slots[slot][0], SAVE_PRESET_BYTES);
        memcpy(image->presets_high[slot], app->eq_slots[slot][1], SAVE_PRESET_BYTES);
    }
    image->eq_marker = EQ_SAVED_MARKER;
    image->eq_high_marker = EQ_SAVED_MARKER;
    image->eq_on = app->eq.on ? 1 : 0;
    image->eq_preamp = app->eq.preamp;
    bands_to(app->eq.bands, image->eq_bands[0], image->eq_bands_high[0]);
    if (app_has_player(app)) {
        image->resume_id = library_track_id(app_current_track(app));
        image->resume_ms = app->player.position_ms;
    }
    image->history_marker = HISTORY_SAVED_MARKER;
    image->history_count = (uint8_t)app->history_count;
    for (int index = 0; index < app->history_count; index++) {
        image->history[index] = library_track_id(app->history[index]);
    }
    int tracks = library_track_count();
    for (int track = 0; track < tracks && image->like_count < SAVE_MAX_LIKES; track++) {
        if (app_is_liked(app, track)) {
            image->likes[image->like_count++] = library_track_id(track);
        }
    }
    int albums = library_album_count();
    for (int album = 0; album < albums && image->like_count < SAVE_MAX_LIKES; album++) {
        if (app_album_liked(app, album)) {
            image->likes[image->like_count++] =
                library_track_id(library_album(album).first_track) | ALBUM_LIKE_FLAG;
        }
    }
}

static bool saved_like(const SavedImage *image, uint32_t id)
{
    for (uint32_t index = 0; index < image->like_count; index++) {
        if (image->likes[index] == id) {
            return true;
        }
    }
    return false;
}

static void restore_history(App *app, const SavedImage *image)
{
    app->history_count = 0;
    if (image->history_marker != HISTORY_SAVED_MARKER || image->history_count > SAVE_HISTORY) {
        return;
    }
    int tracks = library_track_count();
    for (int index = 0; index < image->history_count; index++) {
        for (int track = 0; track < tracks; track++) {
            if (library_track_id(track) == image->history[index]) {
                app->history[app->history_count++] = (uint16_t)track;
                break;
            }
        }
    }
}

static void restore_resume_point(App *app, const SavedImage *image, int track)
{
    Album album = library_album(library_track(track).album);
    uint16_t *tracks = list_storage;
    int count = album.track_count < QUEUE_MAX ? album.track_count : QUEUE_MAX;
    int start = track - album.first_track;
    if (start < 0 || start >= count) {
        tracks[0] = (uint16_t)track;
        count = 1;
        start = 0;
    } else {
        for (int index = 0; index < count; index++) {
            tracks[index] = (uint16_t)(album.first_track + index);
        }
    }
    queue_set(&app->player.queue, tracks, count, start, image->shuffle != 0);
    text_format(app->player.source, sizeof app->player.source, "%s", album.title);
    app->player.playing = false;
    app->player.position_ms = image->resume_ms;
    app->resume_pending = true;
}

void app_import(App *app, const SavedImage *image)
{
    app->player.volume = (uint8_t)clamp(image->volume, 0, APP_VOLUME_MAX);
    app->player.queue.repeat = image->repeat <= REPEAT_ONE ? (RepeatMode)image->repeat : REPEAT_OFF;
    app->player.queue.shuffle = image->shuffle != 0;
    if (image->brightness >= BRIGHTNESS_MIN && image->brightness <= BRIGHTNESS_MAX) {
        app->brightness = image->brightness;
    }
    device_set_brightness(app->brightness);
    app->accent = image->spare < ACCENT_CHOICES ? image->spare : 0;
    ui_set_accent(app->accent);
    if (image->power_marker == POWER_SAVED_MARKER &&
        image->screen_timeout < power_choice_count(POWER_SCREEN_TIMEOUT) &&
        image->auto_off < power_choice_count(POWER_AUTO_OFF)) {
        app->screen_timeout = image->screen_timeout;
        app->auto_off = image->auto_off;
        app->pause_on_unplug = image->pause_on_unplug != 0;
        app->start_screen = image->start_screen < START_SCREENS ? image->start_screen : 0;
        app->replay_mode = image->replay_mode < REPLAY_MODES ? image->replay_mode : 0;
        audio_set_replay_mode(app->replay_mode);
        app->high_gain = image->high_gain == 1;
        app->wheel_speed = (uint8_t)((image->buttons >> 2 & 3) % WHEEL_SPEEDS);
        app->battery_style = (uint8_t)(image->buttons >> 4 & 3);
        chrome_set_battery_style(app->battery_style);
        audio_set_high_gain(app->high_gain);
    }
    for (int slot = 0; slot < SAVE_PRESETS; slot++) {
        memcpy(app->eq_slots[slot][0], image->presets[slot], SAVE_PRESET_BYTES);
        memcpy(app->eq_slots[slot][1], image->presets_high[slot], SAVE_PRESET_BYTES);
    }
    app->eq = eq_defaults();
    if (image->eq_marker == EQ_SAVED_MARKER) {
        bool has_high = image->eq_high_marker == EQ_SAVED_MARKER;
        app->eq.on = image->eq_on != 0;
        app->eq.preamp = has_high ? image->eq_preamp : 0;
        bands_from(app->eq.bands, image->eq_bands[0], image->eq_bands_high[0], has_high);
        app->eq = eq_sanitized(app->eq);
    }
    audio_set_eq(&app->eq);
    int albums = library_album_count();
    for (int album = 0; album < albums && album < APP_MAX_ALBUMS; album++) {
        uint32_t id = library_track_id(library_album(album).first_track) | ALBUM_LIKE_FLAG;
        if (image->like_count <= SAVE_MAX_LIKES && saved_like(image, id)) {
            app->liked_albums[album / 8] |= (uint8_t)(1u << (album % 8));
        }
    }
    int tracks = library_track_count();
    int resume_track = -1;
    for (int track = 0; track < tracks && track < APP_MAX_TRACKS; track++) {
        uint32_t id = library_track_id(track);
        if (image->like_count <= SAVE_MAX_LIKES && saved_like(image, id)) {
            app->liked[track / 8] |= (uint8_t)(1u << (track % 8));
        }
        if (image->resume_id != 0 && id == image->resume_id && resume_track < 0) {
            resume_track = track;
        }
    }
    restore_history(app, image);
    if (resume_track >= 0) {
        restore_resume_point(app, image, resume_track);
    }
    if (app->start_screen >= 1 && app->start_screen <= 2) {
        switch_tab(app, app->start_screen);
    } else if (app->start_screen == 3 && app_has_player(app)) {
        push_view(app, VIEW_PLAYER, 0);
    }
    app->save_wanted = false;
    app->dirty = true;
}

static void advance_playback(App *app, uint32_t elapsed)
{
    Player *player = &app->player;
    if (!player->playing || !app_has_player(app)) {
        return;
    }
    (void)elapsed;
    player->position_ms = audio_position_ms();
    if (!audio_track_ended()) {
        return;
    }
    player->playing = false;
    if (queue_advance(&player->queue)) {
        player->playing = start_track(app, true);
    }
    if (!player->playing) {
        player->position_ms = 0;
    }
    follow_focus(app);
    app->dirty = true;
}

static bool ease(int *value, int target)
{
    int distance = target - *value;
    if (distance == 0) {
        return false;
    }
    int step = distance / SCROLL_EASE;
    *value += step != 0 ? step : distance;
    return true;
}

static bool animate(View *view)
{
    bool moving = ease(&view->scroll_y, view->target_y);
    for (int shelf = 0; shelf < APP_SHELVES; shelf++) {
        int x = view->shelf_x[shelf];
        moving |= ease(&x, view->shelf_target[shelf]);
        view->shelf_x[shelf] = (int16_t)x;
    }
    return moving;
}

static void expire(App *app, uint32_t *until)
{
    if (*until != 0 && (int32_t)(app->now - *until) >= 0) {
        *until = 0;
        app->dirty = true;
    }
}

static uint32_t wireless_signature(void)
{
    uint32_t signature = (uint32_t)wireless_state() | (wireless_failed() ? 0x10u : 0);
    int count = wireless_list_count();
    signature |= (uint32_t)count << 5;
    for (int index = 0; index < count; index++) {
        if (wireless_list_entry(index).connected) {
            signature |= (uint32_t)(index + 1) << 10;
        }
    }
    return signature;
}

void app_tick(App *app, uint32_t now_ms)
{
    uint32_t elapsed = now_ms - app->now;
    app->now = now_ms;
    audio_tick(elapsed);
    advance_playback(app, elapsed);
    finish_scrub(app);
    uint32_t second = app->player.position_ms / 1000;
    if (app_has_player(app) && second != app->shown_second) {
        app->shown_second = second;
        app->dirty = true;
    }
    if (animate(app_view(app))) {
        app->dirty = true;
    }
    if (app->locked && app->unlock_steps != 0 && now_ms - app->unlock_started > UNLOCK_IDLE_MS) {
        app->unlock_steps = 0;
        app->dirty = true;
    }
    if (app->sleep_timer != 0) {
        int32_t left = (int32_t)(app->sleep_deadline - now_ms);
        uint8_t minutes = left > 0 ? (uint8_t)((left + 59999) / 60000) : 0;
        if (minutes == 0) {
            app->sleep_timer = 0;
            app->power_off_wanted = true;
        }
        if (minutes != app->sleep_minutes) {
            app->sleep_minutes = minutes;
            app->dirty = true;
        }
    }
    if (app_view(app)->kind == VIEW_DIAGNOSTICS &&
        now_ms - app->diagnostics_at >= DIAGNOSTICS_REFRESH_MS) {
        app->diagnostics_at = now_ms;
        audio_stats(&app->diagnostics);
        if (app->diagnostics.gap_ms > app->gap_worst_ms) {
            app->gap_worst_ms = app->diagnostics.gap_ms;
            app->gap_worst_region = app->diagnostics.region;
        }
        app->dirty = true;
    }
    uint32_t signature = wireless_signature();
    if (signature != app->wireless_seen) {
        app->wireless_seen = signature;
        app->dirty = true;
    }
    expire(app, &app->volume_until);
    expire(app, &app->toast_until);
}

bool app_wants_frame(const App *app)
{
    return app->dirty;
}

void app_frame_done(App *app)
{
    app->dirty = false;
}

void app_draw(App *app, Canvas *canvas)
{
    gfx_fill(canvas, (Rect){0, 0, SCREEN_W, SCREEN_H}, COLOR_BG);
    View *view = app_view(app);
    if (app->locked) {
        lock_draw(app, canvas);
        chrome_overlays(app, canvas);
        return;
    }
    if (view->kind == VIEW_PLAYER && app_has_player(app)) {
        layout(app, &shared_ui, canvas);
        chrome_overlays(app, canvas);
        return;
    }
    chrome_header(app, canvas);
    gfx_set_clip(canvas, app_viewport(app));
    layout(app, &shared_ui, canvas);
    gfx_reset_clip(canvas);
    if (app_root_view(view)) {
        chrome_nav(app, canvas);
    }
    chrome_overlays(app, canvas);
}
