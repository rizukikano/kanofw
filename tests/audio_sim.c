#include "audio.h"
#include "library.h"

static bool paused;
static bool loaded;
static uint32_t position;
static uint32_t duration;

bool audio_play_track(int track, uint32_t start_ms)
{
    duration = (uint32_t)library_track(track).seconds * 1000;
    loaded = true;
    paused = false;
    position = start_ms;
    return true;
}

void audio_set_paused(bool pause)
{
    paused = pause;
}

void audio_seek_ms(uint32_t position_ms)
{
    position = position_ms;
}

uint32_t audio_position_ms(void)
{
    return position;
}

bool audio_track_ended(void)
{
    bool ended = loaded && position >= duration;
    loaded = loaded && !ended;
    return ended;
}

void audio_set_volume(int volume)
{
    (void)volume;
}

void audio_tick(uint32_t elapsed_ms)
{
    if (loaded && !paused) {
        position += elapsed_ms;
    }
}

#include "device.h"

BatteryState device_battery(void)
{
    return (BatteryState){.known = true, .charging = false, .usb_power = false, .percent = 76,
                          .millivolts = 3940};
}

void device_core1_test(char *text, int capacity)
{
    const char *result = "Runs, 33.3 M loops/s";
    for (int index = 0; index < capacity; index++) {
        text[index] = result[index];
        if (result[index] == 0) {
            break;
        }
    }
}

void device_memory_test(char *text, int capacity)
{
    device_core1_test(text, capacity);
}

void device_set_brightness(int level)
{
    (void)level;
}

void audio_stats(AudioStats *stats)
{
    *stats = (AudioStats){2, 0, 14, "draw", 37, 9, 200, 44100, 16};
}

void audio_set_replay_mode(int mode)
{
    (void)mode;
}

void audio_set_high_gain(bool high)
{
    (void)high;
}

void audio_set_eq(const EqSettings *settings)
{
    (void)settings;
}

#include "wireless.h"

static bool wireless_on = true;
static int connected_entry = 0;

void wireless_set_power(bool on)
{
    wireless_on = on;
}

WirelessState wireless_state(void)
{
    return !wireless_on ? WIRELESS_OFF : connected_entry >= 0 ? WIRELESS_CONNECTED : WIRELESS_READY;
}

bool wireless_failed(void)
{
    return false;
}

void wireless_scan(void)
{
}

int wireless_list_count(void)
{
    return wireless_on ? 3 : 0;
}

WirelessEntry wireless_list_entry(int index)
{
    static const char *const NAMES[3] = {"WH-1000XM5", "JBL Flip 6", "Soundcore Liberty 4"};
    WirelessEntry entry = {{0}, index < 2, index == connected_entry};
    const char *name = NAMES[index];
    for (int position = 0; name[position] != '\0'; position++) {
        entry.name[position] = name[position];
    }
    return entry;
}

void wireless_choose(int index)
{
    connected_entry = connected_entry == index ? -1 : index;
}

bool wireless_connected_name(char *name, int capacity)
{
    if (connected_entry < 0) {
        return false;
    }
    WirelessEntry entry = wireless_list_entry(connected_entry);
    for (int position = 0; position < capacity; position++) {
        name[position] = entry.name[position];
    }
    return true;
}
