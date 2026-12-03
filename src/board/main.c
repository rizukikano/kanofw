#include <stdbool.h>
#include <stdint.h>

#include "app.h"
#include "board.h"
#include "core1.h"
#include "covers.h"
#include "extra_ram.h"
#include "playback.h"
#include "radio.h"
#include "usb.h"
#include "power.h"
#include "device.h"
#include "save_file.h"
#include "gesture.h"
#include "fat.h"
#include "font_file.h"
#include "format.h"
#include "keys.h"
#include "lcd.h"
#include "library_view.h"
#include "sdmmc.h"
#include "timing.h"

enum {
    STRIP_ROWS = 32,
    EVENT_CAPACITY = 8,
    POWER_OFF_HOLD_MS = 1500,
    POWER_DEBOUNCE_MS = 30,
    COVER_IDLE_MS = 120,
    SHUTDOWN_MESSAGE_MS = 2000
};

typedef struct Event {
    AppKey key;
    int amount;
} Event;

typedef struct PowerKey {
    bool armed;
    bool down;
    uint32_t pressed_at;
} PowerKey;

static App app;
static Fat card_fat;
static uint32_t card_sectors;
static FatEntry font_entry;
static uint16_t strip[LCD_WIDTH * STRIP_ROWS];
static ButtonGesture ok_button;
static RepeatButton volume_up;
static RepeatButton volume_down;
static PowerKey power;
static Event events[EVENT_CAPACITY];
static int event_count;
static int wheel_steps;
static bool screen_off;
static uint32_t last_input_ms;
static uint32_t last_busy_ms;
static LowBattery low_battery;
static OutputWatch output_watch;

static void push_event(AppKey key, int amount)
{
    if (event_count < EVENT_CAPACITY) {
        events[event_count++] = (Event){key, amount};
    }
}

static void push_gesture(Gesture gesture)
{
    if (gesture == GESTURE_TAP) {
        push_event(APP_KEY_SELECT, 0);
    } else if (gesture == GESTURE_DOUBLE) {
        push_event(APP_KEY_BACK, 0);
    } else if (gesture == GESTURE_HOLD) {
        push_event(APP_KEY_HOLD, 0);
    }
}

enum {
    SAVE_DELAY_MS = 3000,
    SAVE_WHILE_PLAYING_MS = 60000
};

static SaveFile save_file;
static SavedImage saved_image;
static uint32_t save_due_at;
static bool save_due;
static uint32_t saved_at;

static bool read_save_sector(void *context, uint32_t sector, void *buffer)
{
    return sdmmc_read(context, sector, 1, buffer);
}

static void service_audio(void *context)
{
    (void)context;
    playback_service();
}

static const char *open_save_file(void)
{
    FatEntry entry;
    uint32_t sectors[SAVE_FILE_SECTORS];
    if (!fat_find(&card_fat, "/kanofw.sav", &entry) || entry.is_directory) {
        return "Save file not found (kanofw.sav)";
    }
    if (entry.size < SAVE_FILE_BYTES) {
        static char text[48];
        text_format(text, sizeof text, "Save file is %u bytes, needs 8192", (unsigned)entry.size);
        return text;
    }
    fat_detect_contiguous(&card_fat, &entry);
    for (uint32_t index = 0; index < SAVE_FILE_SECTORS; index++) {
        if (!fat_file_sector(&card_fat, &entry, index, &sectors[index]) ||
            sectors[index] < card_fat.data_start) {
            return "Save file is unreadable";
        }
    }
    save_file_init(&save_file, (SaveDevice){read_save_sector, sdmmc_write, service_audio, 0},
                   sectors);
    return "Save file: ready";
}

static void save_state(void)
{
    save_due = false;
    saved_at = millis();
    if (!save_file.ready) {
        return;
    }
    app_export(&app, &saved_image);
    wireless_export(&saved_image);
    save_file_store(&save_file, &saved_image);
}

static void save_when_due(uint32_t now)
{
    bool wanted = app_take_save_request(&app);
    wanted = wireless_take_save_request() || wanted;
    if (wanted) {
        save_due = true;
        save_due_at = now + SAVE_DELAY_MS;
    }
    if (app.player.playing && now - saved_at >= SAVE_WHILE_PLAYING_MS) {
        save_due = true;
        save_due_at = now;
    }
    if (save_due && (int32_t)(now - save_due_at) >= 0) {
        save_state();
    }
}

const char *service_region;

static void shut_down(const char *message)
{
    save_state();
    playback_shutdown();
    if (message != NULL) {
        lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, 0);
        lcd_draw_text(20, 140, message, 0xFFFF, 0);
        lcd_backlight(true);
        delay_ms(SHUTDOWN_MESSAGE_MS);
    }
    board_power_off();
}

static void set_screen(bool on)
{
    screen_off = !on;
    app_lock(&app);
    lcd_backlight(on);
    app.dirty = on;
}

static void track_power(bool down, uint32_t now)
{
    if (!down) {
        if (power.armed && power.down && now - power.pressed_at >= POWER_DEBOUNCE_MS) {
            set_screen(screen_off);
        }
        power.armed = true;
        power.down = false;
        return;
    }
    if (!power.down) {
        power.down = true;
        power.pressed_at = now;
    }
    if (power.armed && now - power.pressed_at >= POWER_OFF_HOLD_MS) {
        shut_down(NULL);
    }
}

static void push_volume_key(VolumeKey key, int direction)
{
    if (key == VOLUME_KEY_STEP) {
        push_event(APP_KEY_VOLUME, direction);
        return;
    }
    if (key == VOLUME_KEY_HOLD_START) {
        push_event(APP_KEY_VOLUME_HOLD, direction);
    }
    if (key != VOLUME_KEY_NONE) {
        push_event(APP_KEY_SEEK, direction);
    }
}

static void poll_input(void)
{
    uint32_t now = millis();
    Keys keys = keys_poll();
    wheel_steps += keys_take_wheel_steps();
    push_gesture(button_gesture_update(&ok_button, keys.ok, now));
    bool holds = !screen_off && app_volume_holds(&app);
    push_volume_key(volume_key_update(&volume_up, keys.volume_up, now, holds), 1);
    push_volume_key(volume_key_update(&volume_down, keys.volume_down, now, holds), -1);
    track_power(keys.power, now);
    power_service();
    wireless_service();
    playback_service();
    if (wheel_steps != 0 || event_count != 0 || keys.ok || keys.power) {
        last_input_ms = now;
    }
}

static bool input_is_quiet(void *context)
{
    (void)context;
    poll_input();
    return wheel_steps == 0 && event_count == 0;
}

static void load_covers_when_idle(void)
{
    if (screen_off || !covers_wanted() || playback_settling() ||
        millis() - last_input_ms < COVER_IDLE_MS) {
        return;
    }
    if (covers_service(input_is_quiet, 0)) {
        app.dirty = true;
    }
}

static void deliver_events(void)
{
    static const uint8_t WHEEL_DIVIDER[WHEEL_SPEEDS] = {2, 3, 1};
    static int wheel_rest;
    wheel_rest = screen_off ? 0 : wheel_rest + wheel_steps;
    wheel_steps = 0;
    int divider = app.locked ? 1 : WHEEL_DIVIDER[app.wheel_speed];
    int rows = wheel_rest / divider;
    wheel_rest -= rows * divider;
    if (rows != 0) {
        app_key(&app, APP_KEY_WHEEL, rows);
    }
    for (int index = 0; index < event_count; index++) {
        app_key(&app, events[index].key, events[index].amount);
    }
    event_count = 0;
}

static void render_frame(void)
{
    for (int top = 0; top < LCD_HEIGHT; top += STRIP_ROWS) {
        Canvas canvas = gfx_canvas(strip, LCD_WIDTH, top, STRIP_ROWS);
        app_draw(&app, &canvas);
        lcd_blit(0, top, LCD_WIDTH, STRIP_ROWS, strip);
        poll_input();
    }
    app_frame_done(&app);
}

static void show_scan_progress(void *context, int tracks)
{
    (void)context;
    if (tracks % 16 != 0) {
        return;
    }
    char text[40];
    text_format(text, sizeof text, "Found %u songs", (unsigned)tracks);
    lcd_fill_rect(0, 150, LCD_WIDTH, 24, 0);
    lcd_draw_text(70, 152, text, 0xFFFF, 0);
}

static bool read_font(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    (void)context;
    return fat_read(&card_fat, &font_entry, offset, buffer, length) == length;
}

static const char *load_extra_font(void)
{
    bool found = fat_find(&card_fat, "/extra.fnt", &font_entry) ||
                 fat_find(&card_fat, "/kanofw/extra.fnt", &font_entry);
    if (!found || font_entry.is_directory) {
        return "Font file not found (extra.fnt)";
    }
    fat_detect_contiguous(&card_fat, &font_entry);
    return font_file_open(read_font, 0, font_entry.size) ? "Font: loaded" : "Font file is invalid";
}

static void show_load_problem(const LibraryLoad *load)
{
    if (load->memory_ok && !load->truncated) {
        return;
    }
    char text[48];
    text_format(text, sizeof text, "Library full: first %u songs", (unsigned)load->tracks);
    lcd_fill_rect(0, 150, LCD_WIDTH, 24, 0);
    lcd_draw_text(20, 152, load->memory_ok ? text : "Memory test failed", 0xFFFF, 0);
    delay_ms(2500);
}

static FatEntry library_entry;

static bool library_sector(uint32_t index, uint32_t *sector)
{
    return fat_file_sector(&card_fat, &library_entry, index, sector) &&
           *sector >= card_fat.data_start;
}

static bool read_library_sector(void *context, uint32_t index, void *buffer)
{
    uint32_t sector;
    return library_sector(index, &sector) && sdmmc_read(context, sector, 1, buffer);
}

static bool write_library_sector(void *context, uint32_t index, const void *buffer)
{
    uint32_t sector;
    return library_sector(index, &sector) && sdmmc_write(context, sector, buffer);
}

static bool open_library_file(LibraryDevice *device)
{
    if (!fat_find(&card_fat, "/kanofw.lib", &library_entry) || library_entry.is_directory) {
        return false;
    }
    fat_detect_contiguous(&card_fat, &library_entry);
    *device = (LibraryDevice){read_library_sector, write_library_sector, 0,
                              library_entry.size / LIBRARY_SECTOR_BYTES};
    return true;
}

static const char *library_file_status(LibrarySaved saved, bool found)
{
    static const char *const TEXT[] = {"Library: scanned", "Library: loaded from the card",
                                       "Library: scanned and saved", "Library could not be saved"};
    return found ? TEXT[saved] : "Library file not found (kanofw.lib)";
}

static void load_library(void)
{
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, 0);
    lcd_draw_text(66, 120, "Loading music...", 0xFFFF, 0);
    lcd_backlight(true);
    bool core1_room = false;
    if (extra_ram_enable()) {
        uintptr_t base = EXTRA_RAM_BASE + CORE1_AREA_BYTES;
        uint32_t cover_bytes = covers_memory_needed();
        uint32_t ring_bytes = playback_ring_bytes();
        covers_set_memory((void *)base, cover_bytes);
        playback_set_ring((void *)(base + cover_bytes), ring_bytes);
        cover_bytes += ring_bytes;
        library_view_set_scratch((void *)base, cover_bytes);
        uint32_t audio_bytes = (playback_memory_needed() + 3u) & ~3u;
        uint32_t used = CORE1_AREA_BYTES + cover_bytes + audio_bytes;
        playback_set_memory((void *)(base + cover_bytes), audio_bytes);
        core1_room = used + library_view_memory_needed() <= CORE1_DECODER_BASE - EXTRA_RAM_BASE;
        library_view_set_memory((void *)(uintptr_t)(EXTRA_RAM_BASE + used),
                                used < EXTRA_RAM_BYTES ? EXTRA_RAM_BYTES - used : 0);
    }
    SdStatus status = sdmmc_start();
    card_sectors = status.present && status.failure == SD_OK ? status.card.sectors : 0;
    if (status.present && status.failure == SD_OK &&
        fat_mount(&card_fat, (BlockDevice){sdmmc_read, 0})) {
        const char *font_status = load_extra_font();
        core1_load(&card_fat, core1_room);
        LibraryDevice library_file;
        bool library_found = open_library_file(&library_file);
        LibraryLoad load = library_view_load(&card_fat, library_found ? &library_file : NULL,
                                             show_scan_progress, 0);
        show_load_problem(&load);
        lcd_fill_rect(0, 176, LCD_WIDTH, 24, 0);
        lcd_draw_text(10, 178, font_status, 0xFFFF, 0);
        lcd_draw_text(10, 200, open_save_file(), 0xFFFF, 0);
        char names[40];
        uint32_t spare_bytes;
        library_view_spare(&spare_bytes);
        text_format(names, sizeof names, "Name memory free: %u KB", (unsigned)(spare_bytes / 1024));
        lcd_draw_text(10, 222, names, 0xFFFF, 0);
        lcd_draw_text(10, 244, library_file_status(load.saved, library_found), 0xFFFF, 0);
        delay_ms(1000);
    }
}

enum {
    USB_EXIT_HOLD_MS = 1000,
    USB_MESSAGE_MS = 2500
};

static bool usb_read_sectors(void *context, uint32_t lba, uint32_t count, void *buffer)
{
    return sdmmc_read(context, lba, count, buffer);
}

static bool usb_write_sector(void *context, uint32_t lba, const void *buffer)
{
    return sdmmc_write(context, lba, buffer);
}

static void usb_screen(const char *first, const char *second)
{
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, 0);
    lcd_draw_text(20, 120, first, 0xFFFF, 0);
    lcd_draw_text(20, 140, second, 0xFFFF, 0);
}

enum {
    TRACE_MS = 400
};

static uint32_t trace_drawn_at;

static uint32_t now_for_trace(void)
{
    return millis();
}

static void draw_usb_trace(void)
{
    trace_drawn_at = millis();
    UsbTrace trace = usb_trace();
    char line[40];
    lcd_fill_rect(0, 170, LCD_WIDTH, 100, 0);
    text_format(line, sizeof line, "setup %u req %02X rst %u", (unsigned)trace.setups,
                trace.last_request, (unsigned)trace.resets);
    lcd_draw_text(10, 172, line, 0xFFFF, 0);
    text_format(line, sizeof line, "cmd %u op %02X st %u", (unsigned)trace.commands,
                trace.last_opcode, trace.last_status);
    lcd_draw_text(10, 192, line, 0xFFFF, 0);
    text_format(line, sizeof line, "in %u stall %u clr %u", (unsigned)trace.in_packets,
                (unsigned)trace.stalls, (unsigned)trace.halts_cleared);
    lcd_draw_text(10, 212, line, 0xFFFF, 0);
    text_format(line, sizeof line, "msc state %u", trace.msc_state);
    lcd_draw_text(10, 232, line, 0xFFFF, 0);
}

static void start_app(void)
{
    load_library();
    app_init(&app, millis());
    if (save_file_load(&save_file, &saved_image)) {
        app_import(&app, &saved_image);
        wireless_import(&saved_image);
    }
}

static void run_usb_transfer(void)
{
    if (!usb_cable_present()) {
        app_notify(&app, "Connect the USB cable first");
        return;
    }
    if (card_sectors == 0) {
        app_notify(&app, "No SD card");
        return;
    }
    save_state();
    playback_shutdown();
    usb_screen("USB file transfer", "Starting...");
    MscDisk disk = {usb_read_sectors, usb_write_sector, card_sectors, 0};
    if (!usb_start(disk)) {
        usb_screen("USB did not start", "");
        delay_ms(USB_MESSAGE_MS);
    } else {
        usb_screen("USB file transfer", "Hold OK to finish");
        trace_drawn_at = 0;
        bool shown_connected = false;
        uint32_t ok_since = 0;
        bool ok_down = false;
        while (usb_cable_present() && !usb_ejected()) {
            usb_poll();
            if (now_for_trace() - trace_drawn_at >= TRACE_MS) {
                draw_usb_trace();
            }
            if (usb_configured() && !shown_connected) {
                usb_screen("Connected to computer", "Eject it there, or hold OK");
                shown_connected = true;
                trace_drawn_at = 0;
            }
            Keys keys = keys_poll();
            uint32_t now = millis();
            if (keys.ok && !ok_down) {
                ok_since = now;
            }
            ok_down = keys.ok;
            if (ok_down && now - ok_since >= USB_EXIT_HOLD_MS) {
                break;
            }
        }
        usb_stop();
    }
    usb_screen("Updating library...", "");
    start_app();
    while (keys_poll().ok) {
    }
    ok_button = (ButtonGesture){0};
    app.dirty = true;
}

static void receive_usb_audio(UsbAudioFormat format, const uint8_t *packet, uint32_t length)
{
    int frames = usb_audio_unpack(format, packet, length, playback_stream_left(),
                                  playback_stream_right(), USB_AUDIO_MAX_FRAMES);
    playback_stream_write(frames, usb_audio_correction(playback_stream_queued(), format.rate),
                          usb_audio_target_frames(format.rate));
}

static void show_dac_status(const UsbAudioFormat *format)
{
    char line[40];
    lcd_fill_rect(0, 150, LCD_WIDTH, 60, 0);
    if (format != NULL) {
        text_format(line, sizeof line, "%u Hz  %u-bit", (unsigned)format->rate,
                    (unsigned)format->bits);
        lcd_draw_text(20, 152, line, 0xFFFF, 0);
    } else {
        lcd_draw_text(20, 152, "Waiting for sound", 0xFFFF, 0);
    }
    text_format(line, sizeof line, "Volume %u", (unsigned)app.player.volume);
    lcd_draw_text(20, 176, line, 0xFFFF, 0);
}

static void run_usb_dac(void)
{
    if (!usb_cable_present()) {
        app_notify(&app, "Connect the USB cable first");
        return;
    }
    save_state();
    playback_shutdown();
    usb_screen("USB DAC", "Hold OK to finish");
    if (!usb_start_audio(receive_usb_audio)) {
        usb_screen("USB did not start", "");
        delay_ms(USB_MESSAGE_MS);
    } else {
        UsbAudioFormat active = {0, 0};
        uint32_t ok_since = 0;
        bool ok_down = false;
        show_dac_status(NULL);
        while (usb_cable_present()) {
            usb_poll();
            playback_service();
            wireless_service();
            UsbAudioFormat format = {0, 0};
            bool streaming = usb_audio_stream(&format);
            if (format.rate != active.rate || format.bits != active.bits) {
                active = format;
                if (streaming && !playback_stream_open(format.rate, format.bits)) {
                    active = (UsbAudioFormat){0, 0};
                }
                show_dac_status(streaming ? &format : NULL);
            }
            uint32_t now = millis();
            Keys keys = keys_poll();
            int change = (repeat_button_update(&volume_up, keys.volume_up, now) ? 1 : 0) -
                         (repeat_button_update(&volume_down, keys.volume_down, now) ? 1 : 0);
            if (change != 0) {
                app_key(&app, APP_KEY_VOLUME, change);
                show_dac_status(active.rate != 0 ? &active : NULL);
            }
            if (keys.ok && !ok_down) {
                ok_since = now;
            }
            ok_down = keys.ok;
            if (ok_down && now - ok_since >= USB_EXIT_HOLD_MS) {
                break;
            }
        }
        usb_stop();
    }
    playback_shutdown();
    while (keys_poll().ok) {
    }
    ok_button = (ButtonGesture){0};
    app.dirty = true;
}

static void watch_power(uint32_t now)
{
    BatteryState battery = device_battery();
    if (app.player.playing || battery.usb_power) {
        last_busy_ms = now;
    }
    uint32_t idle_ms = now - last_input_ms < now - last_busy_ms ? now - last_input_ms
                                                                 : now - last_busy_ms;
    uint32_t screen_ms = power_choice_ms(POWER_SCREEN_TIMEOUT, app.screen_timeout);
    uint32_t off_ms = power_choice_ms(POWER_AUTO_OFF, app.auto_off);
    if (!screen_off && screen_ms != 0 && now - last_input_ms >= screen_ms) {
        set_screen(false);
    }
    if (app_take_power_off(&app) || (off_ms != 0 && idle_ms >= off_ms)) {
        shut_down(NULL);
    }
    if (low_battery_update(&low_battery, battery, now)) {
        shut_down("Battery low. Turning off.");
    }
    OutputAction action = output_watch_update(&output_watch, power_headphones_present(),
                                              wireless_connected(), app.player.playing, now);
    if (app.pause_on_unplug && action != OUTPUT_KEEP) {
        app_set_playing(&app, action == OUTPUT_RESUME);
    }
}

static void show_boot_name(void)
{
    enum { STEPS = 16, STEP_MS = 30, HOLD_MS = 250 };
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, 0);
    lcd_backlight(true);
    for (uint32_t step = 1; step <= STEPS; step++) {
        uint32_t level = step * 31u / STEPS;
        lcd_draw_text(100, 150, "kanofw", (uint16_t)(level << 11 | level << 6 | level), 0);
        delay_ms(STEP_MS);
    }
    delay_ms(HOLD_MS);
}

static void rescan_card(void)
{
    save_state();
    playback_shutdown();
    library_view_force_rescan();
    start_app();
}

int main(void)
{
    board_init();
    keys_init();
    show_boot_name();
    start_app();
    render_frame();
    lcd_backlight(true);
    last_input_ms = millis();
    last_busy_ms = last_input_ms;
    for (;;) {
        service_region = "input";
        poll_input();
        service_region = "keys";
        deliver_events();
        service_region = "tick";
        app_tick(&app, millis());
        service_region = "save";
        save_when_due(millis());
        int usb_request = app_take_usb_request(&app);
        if (usb_request == APP_USB_STORAGE) {
            run_usb_transfer();
        } else if (usb_request == APP_USB_DAC) {
            run_usb_dac();
        } else if (usb_request == APP_RESCAN) {
            rescan_card();
        }
        if (usb_request != APP_USB_NONE) {
            last_input_ms = millis();
        }
        service_region = "power";
        watch_power(millis());
        if (!screen_off && app_wants_frame(&app)) {
            service_region = "draw";
            render_frame();
        } else {
            service_region = "covers";
            load_covers_when_idle();
        }
    }
}
