#include "usb_audio.h"

#include <stddef.h>

enum {
    ROUTE_GET_DESCRIPTOR = 0x8006,
    ROUTE_GET_INTERFACE = 0x810A,
    ROUTE_SET_INTERFACE = 0x010B,
    DESCRIPTOR_DEVICE = 1,
    DESCRIPTOR_CONFIGURATION = 2,
    STREAMING_INTERFACE = 1,
    CHANNELS = 2,
    LATENCY_DIVISOR = 50
};

static const UsbAudioFormat FORMATS[USB_AUDIO_FORMATS] = {
    {48000, 16}, {48000, 24}, {44100, 16}, {44100, 24}};

static const uint8_t DEVICE_DESCRIPTOR[] = {
    18, 1, 0x10, 0x01, 0, 0, 0, USB_PACKET, 0x09, 0x12, 0x02, 0x00, 0x00, 0x01, 1, 2, 3, 1,
};

static const uint8_t CONFIGURATION_DESCRIPTOR[] = {
    0x09, 0x02, 0xE5, 0x00, 0x02, 0x01, 0x00, 0x80, 0x32, 0x09, 0x04, 0x00, 0x00, 0x00, 0x01, 0x01,
    0x00, 0x00, 0x09, 0x24, 0x01, 0x00, 0x01, 0x1E, 0x00, 0x01, 0x01, 0x0C, 0x24, 0x02, 0x01, 0x01,
    0x01, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00, 0x09, 0x24, 0x03, 0x02, 0x02, 0x03, 0x00, 0x01, 0x00,
    0x09, 0x04, 0x01, 0x00, 0x00, 0x01, 0x02, 0x00, 0x00, 0x09, 0x04, 0x01, 0x01, 0x01, 0x01, 0x02,
    0x00, 0x00, 0x07, 0x24, 0x01, 0x01, 0x01, 0x01, 0x00, 0x0B, 0x24, 0x02, 0x01, 0x02, 0x02, 0x10,
    0x01, 0x80, 0xBB, 0x00, 0x09, 0x05, 0x01, 0x09, 0xC4, 0x00, 0x01, 0x00, 0x00, 0x07, 0x25, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x09, 0x04, 0x01, 0x02, 0x01, 0x01, 0x02, 0x00, 0x00, 0x07, 0x24, 0x01,
    0x01, 0x01, 0x01, 0x00, 0x0B, 0x24, 0x02, 0x01, 0x02, 0x03, 0x18, 0x01, 0x80, 0xBB, 0x00, 0x09,
    0x05, 0x01, 0x09, 0x26, 0x01, 0x01, 0x00, 0x00, 0x07, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x09,
    0x04, 0x01, 0x03, 0x01, 0x01, 0x02, 0x00, 0x00, 0x07, 0x24, 0x01, 0x01, 0x01, 0x01, 0x00, 0x0B,
    0x24, 0x02, 0x01, 0x02, 0x02, 0x10, 0x01, 0x44, 0xAC, 0x00, 0x09, 0x05, 0x01, 0x09, 0xB4, 0x00,
    0x01, 0x00, 0x00, 0x07, 0x25, 0x01, 0x00, 0x00, 0x00, 0x00, 0x09, 0x04, 0x01, 0x04, 0x01, 0x01,
    0x02, 0x00, 0x00, 0x07, 0x24, 0x01, 0x01, 0x01, 0x01, 0x00, 0x0B, 0x24, 0x02, 0x01, 0x02, 0x03,
    0x18, 0x01, 0x44, 0xAC, 0x00, 0x09, 0x05, 0x01, 0x09, 0x0E, 0x01, 0x01, 0x00, 0x00, 0x07, 0x25,
    0x01, 0x00, 0x00, 0x00, 0x00,
};

void usb_audio_reset(UsbAudio *audio)
{
    audio->alt = 0;
}

static UsbReply data_reply(const uint8_t *data, uint16_t length, UsbSetup setup)
{
    return (UsbReply){USB_REPLY_DATA, data, length < setup.length ? length : setup.length,
                      USB_ACTION_NONE, 0};
}

UsbReply usb_audio_setup(UsbAudio *audio, UsbSetup setup)
{
    uint16_t route = (uint16_t)(setup.request_type << 8 | setup.request);
    uint8_t descriptor = (uint8_t)(setup.value >> 8);
    if (route == ROUTE_GET_DESCRIPTOR && descriptor == DESCRIPTOR_DEVICE) {
        return data_reply(DEVICE_DESCRIPTOR, sizeof DEVICE_DESCRIPTOR, setup);
    }
    if (route == ROUTE_GET_DESCRIPTOR && descriptor == DESCRIPTOR_CONFIGURATION) {
        return data_reply(CONFIGURATION_DESCRIPTOR, sizeof CONFIGURATION_DESCRIPTOR, setup);
    }
    bool streaming = setup.index == STREAMING_INTERFACE;
    if (route == ROUTE_GET_INTERFACE && setup.index <= STREAMING_INTERFACE) {
        audio->reply = streaming ? audio->alt : 0;
        return data_reply(&audio->reply, 1, setup);
    }
    if (route == ROUTE_SET_INTERFACE) {
        if (setup.index > STREAMING_INTERFACE || setup.value > (streaming ? USB_AUDIO_FORMATS : 0)) {
            return (UsbReply){USB_REPLY_STALL, NULL, 0, USB_ACTION_NONE, 0};
        }
        if (streaming) {
            audio->alt = (uint8_t)setup.value;
        }
        return (UsbReply){USB_REPLY_ACK, NULL, 0, USB_ACTION_STREAM, streaming ? audio->alt : 0};
    }
    UsbReply reply = usb_device_setup(setup);
    if (reply.action == USB_ACTION_CONFIGURE) {
        audio->alt = 0;
    }
    return reply;
}

bool usb_audio_format(const UsbAudio *audio, UsbAudioFormat *format)
{
    if (audio->alt == 0 || audio->alt > USB_AUDIO_FORMATS) {
        return false;
    }
    *format = FORMATS[audio->alt - 1];
    return true;
}

int usb_audio_unpack(UsbAudioFormat format, const uint8_t *packet, uint32_t length, int32_t *left,
                     int32_t *right, int capacity)
{
    uint32_t sample_bytes = format.bits / 8u;
    uint32_t frames = length / (sample_bytes * CHANNELS);
    frames = frames > (uint32_t)capacity ? (uint32_t)capacity : frames;
    for (uint32_t frame = 0; frame < frames; frame++) {
        for (uint32_t channel = 0; channel < CHANNELS; channel++) {
            const uint8_t *bytes = packet + (frame * CHANNELS + channel) * sample_bytes;
            uint32_t value = 0;
            for (uint32_t index = 0; index < sample_bytes; index++) {
                value |= (uint32_t)bytes[index] << (8 * index);
            }
            uint32_t sign = 1u << (format.bits - 1);
            int32_t sample = (int32_t)((value ^ sign) - sign);
            if (channel == 0) {
                left[frame] = sample;
            } else {
                right[frame] = sample;
            }
        }
    }
    return (int)frames;
}

uint32_t usb_audio_target_frames(uint32_t rate)
{
    return rate / LATENCY_DIVISOR;
}

int usb_audio_correction(uint32_t queued_frames, uint32_t rate)
{
    uint32_t target = usb_audio_target_frames(rate);
    if (queued_frames > target + target / 2) {
        return -1;
    }
    return queued_frames < target / 2 ? 1 : 0;
}
