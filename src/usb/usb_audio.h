#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "usb_device.h"

enum {
    USB_AUDIO_FORMATS = 4,
    USB_AUDIO_MAX_PACKET = 294,
    USB_AUDIO_MAX_FRAMES = 50
};

typedef struct UsbAudioFormat {
    uint32_t rate;
    uint8_t bits;
} UsbAudioFormat;

typedef struct UsbAudio {
    uint8_t alt;
    uint8_t reply;
} UsbAudio;

void usb_audio_reset(UsbAudio *audio);
UsbReply usb_audio_setup(UsbAudio *audio, UsbSetup setup);
bool usb_audio_format(const UsbAudio *audio, UsbAudioFormat *format);
int usb_audio_unpack(UsbAudioFormat format, const uint8_t *packet, uint32_t length, int32_t *left,
                     int32_t *right, int capacity);
uint32_t usb_audio_target_frames(uint32_t rate);
int usb_audio_correction(uint32_t queued_frames, uint32_t rate);
