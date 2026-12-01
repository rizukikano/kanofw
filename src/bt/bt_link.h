#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    BT_ADDRESS_BYTES = 6,
    BT_NAME_BYTES = 24,
    BT_MAX_FOUND = 8,
    BT_FRAME_BYTES = 10,
    BT_RX_BYTES = 128
};

typedef enum BtState {
    BT_OFF,
    BT_STARTING,
    BT_READY,
    BT_SCANNING,
    BT_CONNECTING,
    BT_CONNECTED,
    BT_NO_REPLY
} BtState;

typedef struct BtDevice {
    uint8_t address[BT_ADDRESS_BYTES];
    char name[BT_NAME_BYTES];
} BtDevice;

typedef struct BtFrame {
    uint8_t bytes[BT_FRAME_BYTES];
    uint8_t length;
} BtFrame;

typedef struct BtLink {
    uint8_t rx[BT_RX_BYTES];
    BtDevice found[BT_MAX_FOUND];
    BtDevice target;
    BtDevice connected;
    uint32_t last_byte_ms;
    uint32_t heard_ms;
    uint32_t state_since;
    uint32_t last_query;
    BtState state;
    uint8_t rx_length;
    uint8_t found_count;
    char version;
    bool reconnect;
    bool answered;
    bool repeated;
    bool verify;
    bool paired;
    bool streaming;
    bool pairing_failed;
} BtLink;

void bt_power_on(BtLink *link, uint32_t now_ms);
void bt_power_off(BtLink *link);
void bt_receive(BtLink *link, uint8_t byte, uint32_t now_ms);
bool bt_poll(BtLink *link, uint32_t now_ms, BtFrame *frame);
bool bt_scan(BtLink *link, uint32_t now_ms, BtFrame *frame);
bool bt_stop_scan(BtLink *link, uint32_t now_ms, BtFrame *frame);
bool bt_connect(BtLink *link, const BtDevice *device, bool reconnect, uint32_t now_ms,
                BtFrame *frame);
bool bt_disconnect(BtLink *link, uint32_t now_ms, BtFrame *frame);
bool bt_set_stream(BtLink *link, bool on, uint32_t now_ms, BtFrame *frame);
BtState bt_state(const BtLink *link);
int bt_found_count(const BtLink *link);
const BtDevice *bt_found(const BtLink *link, int index);
const BtDevice *bt_connected_device(const BtLink *link);
bool bt_streaming(const BtLink *link);
bool bt_pairing_failed(const BtLink *link);
