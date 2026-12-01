#include "bt_link.h"

#include <string.h>

enum {
    STARTUP_SILENCE_MS = 5000,
    RETRY_MS = 4000,
    GIVE_UP_MS = 30000,
    QUERY_MS = 3000,
    INTERBYTE_SILENCE_MS = 2,
    MAX_SCAN_PAYLOAD = 38,
    FOUND_PAYLOAD_MIN = BT_ADDRESS_BYTES + 1,
    STREAM_LEVEL_ON = 0x1E,
    STREAM_LEVEL_OFF = 0x00,
    STATUS_FRAME_BYTES = 3,
    STATUS_CONNECTED_HEADER = 5,
    SCAN_HEADER = 4,
    ACK_FRAME_BYTES = 4,
    BARE_FRAME_BYTES = 2
};

_Static_assert(sizeof(BtLink) <= 600, "link state stays small");
_Static_assert(BT_RX_BYTES - 1 >= STATUS_CONNECTED_HEADER + 99, "largest frame fits the buffer");

static void enter_state(BtLink *link, BtState state, uint32_t now_ms)
{
    if (link->state == BT_CONNECTED && state != BT_CONNECTED) {
        link->streaming = false;
    }
    link->state = state;
    link->state_since = now_ms;
    link->last_query = now_ms;
}

static void simple_command(BtFrame *frame, char letter)
{
    frame->bytes[0] = 'C';
    frame->bytes[1] = (uint8_t)letter;
    frame->bytes[2] = '0';
    frame->bytes[3] = '0';
    frame->bytes[4] = 0;
    frame->length = 5;
}

static void address_command(const BtLink *link, BtFrame *frame)
{
    frame->bytes[0] = 'C';
    frame->bytes[1] = link->reconnect ? 'H' : 'L';
    frame->bytes[2] = '0';
    frame->bytes[3] = '6';
    memcpy(&frame->bytes[4], link->target.address, BT_ADDRESS_BYTES);
    frame->length = BT_FRAME_BYTES;
}

static bool is_digit(uint8_t byte)
{
    return byte >= '0' && byte <= '9';
}

static int two_digits(const uint8_t *bytes)
{
    if (!is_digit(bytes[0]) || !is_digit(bytes[1])) {
        return -1;
    }
    return (bytes[0] - '0') * 10 + (bytes[1] - '0');
}

static bool is_pair(const uint8_t *bytes, char first, char second)
{
    return bytes[0] == (uint8_t)first && bytes[1] == (uint8_t)second;
}

static uint8_t acknowledgement_length(const uint8_t *frame, uint8_t available, bool *known)
{
    *known = true;
    if (available >= 3 && frame[2] != 'O' && frame[2] != 'E') {
        return BARE_FRAME_BYTES;
    }
    if (available < ACK_FRAME_BYTES) {
        *known = false;
        return BARE_FRAME_BYTES;
    }
    if (is_pair(&frame[2], 'O', 'K') || is_pair(&frame[2], 'E', 'R')) {
        return ACK_FRAME_BYTES;
    }
    return BARE_FRAME_BYTES;
}

static uint8_t frame_length(const uint8_t *frame, uint8_t available, bool *known)
{
    *known = true;
    switch (frame[1]) {
    case 'S': {
        if (available < SCAN_HEADER) {
            break;
        }
        int payload = two_digits(&frame[2]);
        return payload >= 0 && payload < MAX_SCAN_PAYLOAD ? (uint8_t)(SCAN_HEADER + payload)
                                                          : SCAN_HEADER;
    }
    case 'Q': {
        if (available < STATUS_FRAME_BYTES) {
            break;
        }
        if (frame[2] != 'O' && frame[2] != 'o') {
            return STATUS_FRAME_BYTES;
        }
        if (available < STATUS_CONNECTED_HEADER) {
            break;
        }
        int payload = two_digits(&frame[3]);
        return (uint8_t)(STATUS_CONNECTED_HEADER + (payload > 0 ? payload : 0));
    }
    case 'T':
    case 'H':
        return acknowledgement_length(frame, available, known);
    case 'V':
    case 'K':
    case 'L':
        return ACK_FRAME_BYTES;
    case 'A':
    case 'B':
    case 'P':
    case 'C':
        return BARE_FRAME_BYTES;
    default:
        return 1;
    }
    *known = false;
    return 0;
}

static void read_device(BtDevice *device, const uint8_t *payload, int length)
{
    memcpy(device->address, payload, BT_ADDRESS_BYTES);
    int name_length = 0;
    while (name_length < length - BT_ADDRESS_BYTES && name_length < BT_NAME_BYTES - 1 &&
           payload[BT_ADDRESS_BYTES + name_length] != 0) {
        device->name[name_length] = (char)payload[BT_ADDRESS_BYTES + name_length];
        name_length++;
    }
    memset(&device->name[name_length], 0, (size_t)(BT_NAME_BYTES - name_length));
}

static void handle_scan_result(BtLink *link, const uint8_t *frame, uint8_t total, uint32_t now_ms)
{
    bool ends = is_pair(&frame[2], 'E', 'N') ||
                (total == SCAN_HEADER && !is_pair(&frame[2], 'E', 'R'));
    if (ends) {
        if (link->state == BT_SCANNING) {
            enter_state(link, BT_READY, now_ms);
        }
        return;
    }
    int payload = total - SCAN_HEADER;
    if (payload < FOUND_PAYLOAD_MIN || link->found_count >= BT_MAX_FOUND) {
        return;
    }
    for (int index = 0; index < link->found_count; index++) {
        if (memcmp(link->found[index].address, &frame[SCAN_HEADER], BT_ADDRESS_BYTES) == 0) {
            return;
        }
    }
    read_device(&link->found[link->found_count], &frame[SCAN_HEADER], payload);
    link->found_count++;
}

static void handle_status(BtLink *link, const uint8_t *frame, uint8_t total, uint32_t now_ms)
{
    uint8_t status = frame[2];
    if (status == 'O' || status == 'o') {
        int payload = total - STATUS_CONNECTED_HEADER;
        if (payload < BT_ADDRESS_BYTES) {
            return;
        }
        read_device(&link->connected, &frame[STATUS_CONNECTED_HEADER], payload);
        link->verify = false;
        if (link->state != BT_CONNECTED) {
            enter_state(link, BT_CONNECTED, now_ms);
        }
    } else if (status == 'S' || status == 'L' || status == 'I') {
        if (link->state == BT_CONNECTED) {
            enter_state(link, BT_READY, now_ms);
        }
        link->verify = false;
    }
}

static void handle_pairing_reply(BtLink *link, const uint8_t *frame, uint8_t total, uint32_t now_ms)
{
    bool bare = total == BARE_FRAME_BYTES && frame[1] == 'H';
    if (total == ACK_FRAME_BYTES && is_pair(&frame[2], 'E', 'R')) {
        link->pairing_failed = true;
        link->verify = false;
        if (link->state == BT_CONNECTING) {
            enter_state(link, BT_READY, now_ms);
        }
    } else if ((total == ACK_FRAME_BYTES && is_pair(&frame[2], 'O', 'K')) || bare) {
        if (link->state == BT_CONNECTING || link->state == BT_READY ||
            link->state == BT_CONNECTED) {
            link->verify = true;
            link->paired = true;
        }
    }
}

static void handle_frame(BtLink *link, const uint8_t *frame, uint8_t total, uint32_t now_ms)
{
    link->answered = true;
    link->heard_ms = now_ms;
    switch (frame[1]) {
    case 'S':
        handle_scan_result(link, frame, total, now_ms);
        break;
    case 'Q':
        handle_status(link, frame, total, now_ms);
        break;
    case 'V':
        link->version = (char)frame[3];
        if (link->state == BT_STARTING) {
            enter_state(link, BT_READY, now_ms);
        }
        break;
    case 'L':
    case 'H':
        handle_pairing_reply(link, frame, total, now_ms);
        break;
    case 'T':
        if (link->state == BT_CONNECTED || link->state == BT_CONNECTING) {
            enter_state(link, BT_READY, now_ms);
        }
        break;
    default:
        break;
    }
}

static void parse_buffer(BtLink *link, uint32_t now_ms, bool silent)
{
    uint8_t position = 0;
    while (position < link->rx_length) {
        const uint8_t *frame = &link->rx[position];
        uint8_t available = (uint8_t)(link->rx_length - position);
        if (frame[0] != 'C') {
            position++;
            continue;
        }
        if (available < 2) {
            if (silent) {
                position = link->rx_length;
            }
            break;
        }
        bool known;
        uint8_t total = frame_length(frame, available, &known);
        if (!known && silent && (frame[1] == 'T' || frame[1] == 'H')) {
            total = BARE_FRAME_BYTES;
            known = true;
        }
        if (!known || total > available) {
            if (silent) {
                position = link->rx_length;
            }
            break;
        }
        if (total > 1) {
            handle_frame(link, frame, total, now_ms);
        }
        position = (uint8_t)(position + total);
    }
    link->rx_length = (uint8_t)(link->rx_length - position);
    memmove(link->rx, &link->rx[position], link->rx_length);
}

void bt_power_on(BtLink *link, uint32_t now_ms)
{
    memset(link, 0, sizeof *link);
    link->heard_ms = now_ms;
    enter_state(link, BT_STARTING, now_ms);
}

void bt_power_off(BtLink *link)
{
    memset(link, 0, sizeof *link);
}

void bt_receive(BtLink *link, uint8_t byte, uint32_t now_ms)
{
    if (link->state == BT_OFF) {
        return;
    }
    if (link->rx_length == BT_RX_BYTES) {
        parse_buffer(link, now_ms, false);
        if (link->rx_length == BT_RX_BYTES) {
            memmove(link->rx, &link->rx[1], BT_RX_BYTES - 1);
            link->rx_length--;
        }
    }
    link->rx[link->rx_length++] = byte;
    link->last_byte_ms = now_ms;
}

static bool query_due(const BtLink *link, uint32_t now_ms)
{
    bool eligible = link->state == BT_READY || link->state == BT_CONNECTED ||
                    (link->state == BT_CONNECTING && link->paired);
    return eligible && (link->verify || now_ms - link->last_query >= QUERY_MS);
}

bool bt_poll(BtLink *link, uint32_t now_ms, BtFrame *frame)
{
    if (link->state == BT_OFF) {
        return false;
    }
    bool silent = link->rx_length > 0 && now_ms - link->last_byte_ms >= INTERBYTE_SILENCE_MS;
    parse_buffer(link, now_ms, silent);
    uint32_t elapsed = now_ms - link->state_since;
    switch (link->state) {
    case BT_STARTING:
        if (now_ms - link->heard_ms >= STARTUP_SILENCE_MS) {
            enter_state(link, BT_NO_REPLY, now_ms);
        }
        return false;
    case BT_SCANNING:
        if (elapsed >= GIVE_UP_MS) {
            enter_state(link, BT_READY, now_ms);
            simple_command(frame, 'P');
            return true;
        }
        if (!link->answered && !link->repeated && elapsed >= RETRY_MS) {
            link->repeated = true;
            simple_command(frame, 'S');
            return true;
        }
        return false;
    case BT_CONNECTING:
        if (elapsed >= GIVE_UP_MS) {
            link->pairing_failed = true;
            enter_state(link, BT_READY, now_ms);
            simple_command(frame, 'T');
            return true;
        }
        break;
    default:
        break;
    }
    if (query_due(link, now_ms)) {
        link->verify = false;
        link->last_query = now_ms;
        simple_command(frame, 'Q');
        return true;
    }
    if (link->state == BT_CONNECTING && !link->answered && !link->repeated &&
        elapsed >= RETRY_MS) {
        link->repeated = true;
        address_command(link, frame);
        return true;
    }
    return false;
}

bool bt_scan(BtLink *link, uint32_t now_ms, BtFrame *frame)
{
    if (link->state != BT_READY) {
        return false;
    }
    enter_state(link, BT_SCANNING, now_ms);
    link->found_count = 0;
    link->answered = false;
    link->repeated = false;
    simple_command(frame, 'S');
    return true;
}

bool bt_stop_scan(BtLink *link, uint32_t now_ms, BtFrame *frame)
{
    if (link->state != BT_SCANNING) {
        return false;
    }
    enter_state(link, BT_READY, now_ms);
    simple_command(frame, 'P');
    return true;
}

bool bt_connect(BtLink *link, const BtDevice *device, bool reconnect, uint32_t now_ms,
                BtFrame *frame)
{
    if (device == NULL || (link->state != BT_READY && link->state != BT_SCANNING)) {
        return false;
    }
    link->target = *device;
    link->reconnect = reconnect;
    link->pairing_failed = false;
    link->paired = false;
    link->answered = false;
    link->repeated = false;
    enter_state(link, BT_CONNECTING, now_ms);
    address_command(link, frame);
    return true;
}

bool bt_disconnect(BtLink *link, uint32_t now_ms, BtFrame *frame)
{
    if (link->state == BT_CONNECTING) {
        enter_state(link, BT_READY, now_ms);
    } else if (link->state != BT_CONNECTED) {
        return false;
    }
    link->verify = false;
    simple_command(frame, 'T');
    return true;
}

bool bt_set_stream(BtLink *link, bool on, uint32_t now_ms, BtFrame *frame)
{
    (void)now_ms;
    if (link->state != BT_CONNECTED) {
        return false;
    }
    frame->bytes[0] = 'C';
    frame->bytes[1] = 'Y';
    frame->bytes[2] = '0';
    frame->bytes[3] = on ? STREAM_LEVEL_ON : STREAM_LEVEL_OFF;
    frame->bytes[4] = 0;
    frame->length = 5;
    link->streaming = on;
    return true;
}

BtState bt_state(const BtLink *link)
{
    return link->state;
}

int bt_found_count(const BtLink *link)
{
    return link->found_count;
}

const BtDevice *bt_found(const BtLink *link, int index)
{
    return index >= 0 && index < link->found_count ? &link->found[index] : NULL;
}

const BtDevice *bt_connected_device(const BtLink *link)
{
    return link->state == BT_CONNECTED ? &link->connected : NULL;
}

bool bt_streaming(const BtLink *link)
{
    return link->streaming;
}

bool bt_pairing_failed(const BtLink *link)
{
    return link->pairing_failed;
}
