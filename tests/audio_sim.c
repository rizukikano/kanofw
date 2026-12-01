#include "audio.h"

static bool paused;
static bool loaded;
static uint32_t position;

bool audio_play_track(int track, uint32_t start_ms)
{
    (void)track;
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
    return false;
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

void device_set_brightness(int level)
{
    (void)level;
}

void audio_set_eq(int preset)
{
    (void)preset;
}
