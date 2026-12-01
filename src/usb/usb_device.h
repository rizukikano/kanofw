#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    USB_PACKET = 64,
    USB_BULK_IN_ENDPOINT = 0x81,
    USB_BULK_OUT_ENDPOINT = 0x01
};

typedef struct UsbSetup {
    uint8_t request_type;
    uint8_t request;
    uint16_t value;
    uint16_t index;
    uint16_t length;
} UsbSetup;

typedef enum UsbReplyKind {
    USB_REPLY_ACK,
    USB_REPLY_DATA,
    USB_REPLY_STALL
} UsbReplyKind;

typedef enum UsbAction {
    USB_ACTION_NONE,
    USB_ACTION_SET_ADDRESS,
    USB_ACTION_CONFIGURE,
    USB_ACTION_CLEAR_HALT,
    USB_ACTION_MSC_RESET,
    USB_ACTION_STREAM
} UsbAction;

typedef struct UsbReply {
    UsbReplyKind kind;
    const uint8_t *data;
    uint16_t length;
    UsbAction action;
    uint16_t value;
} UsbReply;

UsbSetup usb_setup_parse(const uint8_t bytes[8]);
UsbReply usb_device_setup(UsbSetup setup);
