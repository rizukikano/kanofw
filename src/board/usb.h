#pragma once

#include <stdbool.h>

#include "msc.h"
#include "usb_audio.h"

bool usb_cable_present(void);
typedef void (*UsbAudioSink)(UsbAudioFormat format, const uint8_t *packet, uint32_t length);

bool usb_start(MscDisk disk);
bool usb_start_audio(UsbAudioSink sink);
bool usb_audio_stream(UsbAudioFormat *format);
void usb_poll(void);
void usb_stop(void);
bool usb_configured(void);
bool usb_ejected(void);

typedef struct UsbTrace {
    uint32_t setups;
    uint32_t commands;
    uint32_t in_packets;
    uint32_t stalls;
    uint32_t halts_cleared;
    uint32_t resets;
    uint8_t last_request;
    uint8_t last_opcode;
    uint8_t last_status;
    uint8_t msc_state;
} UsbTrace;

UsbTrace usb_trace(void);
