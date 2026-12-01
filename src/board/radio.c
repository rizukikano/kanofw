#include "radio.h"

#include <string.h>

#include "bt_link.h"
#include "cru.h"
#include "dac.h"
#include "gpio.h"
#include "regs.h"
#include "timing.h"
#include "wireless.h"

#define UART1_BASE 0x400B0000u
#define UART_DATA 0x00u
#define UART_DIVISOR_HIGH 0x04u
#define UART_INTERRUPT_ENABLE 0x04u
#define UART_LINE_CONTROL 0x0Cu
#define UART_MODEM_CONTROL 0x10u
#define UART_LINE_STATUS 0x14u
#define UART_STATUS 0x7Cu
#define UART_SOFTWARE_RESET 0x88u
#define UART_FIFO_ENABLE 0x98u
#define UART_RX_TRIGGER 0x9Cu
#define UART_TX_EMPTY_TRIGGER 0xA0u
#define UART_DMA_ACK 0xA8u
#define GRF_IOMUX_CON (GRF_BASE + 0xBCu)
#define GRF_UART1_GROUP_A 0x02000000u
#define CRU_UART_CLOCK 0x38u
#define CRU_UART1_CRYSTAL 0x00C00040u
#define CRU_UART1_DIVIDER_ONE 0x003F0000u

enum {
    UART1_RESET = 0x08,
    UART1_GATE = 0x1D,
    UART1_BUS_GATE = 0x89,
    RESET_ALL = 7,
    RESET_FIFOS = 6,
    LINE_8N1 = 3,
    DIVISOR_LATCH = 0x80,
    DIVISOR_115200 = 13,
    LINE_DATA_READY = 0x01,
    STATUS_TX_NOT_FULL = 0x02,
    TX_WAIT_POLLS = 100000,
    RX_BYTES_PER_SERVICE = 256,
    ALTERNATE_FUNCTION = 1,
    RECONNECT_RETRY_MS = 8000
};

static const Pin MODULE_POWER = {2, 7};
static const Pin UART_PIN_A = {2, 16};
static const Pin UART_PIN_B = {2, 17};

static BtLink radio_link;
static SavedDevice saved[SAVE_MAX_DEVICES];
static int saved_count;
static uint32_t last_attempt_ms;
static int next_saved;
static bool powered;
static bool enabled;
static bool auto_reconnect;
static bool was_connected;
static bool route_on;
static bool save_requested;

static void uart_write(uint32_t offset, uint32_t value)
{
    REG(UART1_BASE + offset) = value;
}

static uint32_t uart_read(uint32_t offset)
{
    return REG(UART1_BASE + offset);
}

static void pins_off(void)
{
    gpio_use_as_gpio(MODULE_POWER);
    gpio_output(MODULE_POWER, false);
    gpio_use_as_gpio(UART_PIN_B);
    gpio_output(UART_PIN_B, false);
    gpio_use_as_gpio(UART_PIN_A);
    gpio_output(UART_PIN_A, false);
}

static void uart_open(void)
{
    REG(GRF_IOMUX_CON) = GRF_UART1_GROUP_A;
    cru_reset(UART1_RESET, true);
    delay_ms(1);
    cru_reset(UART1_RESET, false);
    cru_gate(UART1_GATE, true);
    cru_gate(UART1_BUS_GATE, true);
    cru_write(CRU_UART_CLOCK, CRU_UART1_CRYSTAL);
    cru_write(CRU_UART_CLOCK, CRU_UART1_DIVIDER_ONE);
    uart_write(UART_SOFTWARE_RESET, RESET_ALL);
    uart_write(UART_INTERRUPT_ENABLE, 0);
    uart_write(UART_DMA_ACK, 1);
    uart_write(UART_MODEM_CONTROL, 0);
    uart_write(UART_FIFO_ENABLE, 1);
    uart_write(UART_RX_TRIGGER, 0);
    uart_write(UART_TX_EMPTY_TRIGGER, 0);
    uart_write(UART_LINE_CONTROL, LINE_8N1);
    uart_write(UART_LINE_CONTROL, LINE_8N1 | DIVISOR_LATCH);
    uart_write(UART_DATA, DIVISOR_115200);
    uart_write(UART_DIVISOR_HIGH, 0);
    uart_write(UART_LINE_CONTROL, LINE_8N1);
    uart_write(UART_SOFTWARE_RESET, RESET_FIFOS);
    gpio_set_function(UART_PIN_A, ALTERNATE_FUNCTION);
    gpio_set_function(UART_PIN_B, ALTERNATE_FUNCTION);
}

static void send(const BtFrame *frame)
{
    for (uint8_t index = 0; index < frame->length; index++) {
        uint32_t polls = 0;
        while ((uart_read(UART_STATUS) & STATUS_TX_NOT_FULL) == 0 && polls < TX_WAIT_POLLS) {
            polls++;
        }
        uart_write(UART_DATA, frame->bytes[index]);
    }
}

static void receive(uint32_t now)
{
    for (int count = 0; count < RX_BYTES_PER_SERVICE; count++) {
        if ((uart_read(UART_LINE_STATUS) & LINE_DATA_READY) == 0) {
            break;
        }
        bt_receive(&radio_link, (uint8_t)uart_read(UART_DATA), now);
    }
}

static void copy_name(char *target, const char *source, size_t capacity)
{
    size_t index = 0;
    for (; index + 1 < capacity && source[index] != '\0'; index++) {
        target[index] = source[index];
    }
    memset(target + index, 0, capacity - index);
}

static bool same_address(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, BT_ADDRESS_BYTES) == 0;
}

static int saved_index(const uint8_t *address)
{
    for (int index = 0; index < saved_count; index++) {
        if (same_address(saved[index].address, address)) {
            return index;
        }
    }
    return -1;
}

static void remember_connected(void)
{
    const BtDevice *device = bt_connected_device(&radio_link);
    if (device == NULL) {
        return;
    }
    int position = saved_index(device->address);
    if (position < 0) {
        position = saved_count < SAVE_MAX_DEVICES ? saved_count++ : SAVE_MAX_DEVICES - 1;
    }
    for (int index = position; index > 0; index--) {
        saved[index] = saved[index - 1];
    }
    memcpy(saved[0].address, device->address, BT_ADDRESS_BYTES);
    copy_name(saved[0].name, device->name, sizeof saved[0].name);
    next_saved = 0;
    save_requested = true;
}

static void try_saved_device(uint32_t now)
{
    if (!auto_reconnect || saved_count == 0 || bt_state(&radio_link) != BT_READY ||
        (last_attempt_ms != 0 && now - last_attempt_ms < RECONNECT_RETRY_MS)) {
        return;
    }
    BtDevice device = {0};
    next_saved %= saved_count;
    memcpy(device.address, saved[next_saved].address, BT_ADDRESS_BYTES);
    memcpy(device.name, saved[next_saved].name, sizeof device.name - 1);
    next_saved++;
    last_attempt_ms = now | 1u;
    BtFrame frame;
    if (bt_connect(&radio_link, &device, true, now, &frame)) {
        send(&frame);
    }
}

static void follow_connection(uint32_t now)
{
    bool connected = bt_state(&radio_link) == BT_CONNECTED;
    if (connected && !was_connected) {
        remember_connected();
    } else if (!connected && was_connected) {
        auto_reconnect = true;
        last_attempt_ms = now | 1u;
    }
    was_connected = connected;
    BtFrame frame;
    if (connected && route_on != bt_streaming(&radio_link) && bt_set_stream(&radio_link, route_on, now, &frame)) {
        send(&frame);
    }
    try_saved_device(now);
}

void wireless_service(void)
{
    if (!powered) {
        return;
    }
    uint32_t now = millis();
    receive(now);
    BtFrame frame;
    if (bt_poll(&radio_link, now, &frame)) {
        send(&frame);
    }
    follow_connection(now);
    if (bt_state(&radio_link) == BT_NO_REPLY) {
        pins_off();
        powered = false;
        enabled = false;
        dac_route_bluetooth(false);
        route_on = false;
        save_requested = true;
    }
}

bool wireless_connected(void)
{
    return powered && bt_state(&radio_link) == BT_CONNECTED;
}

void wireless_set_route(bool to_module)
{
    route_on = to_module && wireless_connected();
    dac_route_bluetooth(route_on);
    BtFrame frame;
    if (powered && bt_state(&radio_link) == BT_CONNECTED && bt_set_stream(&radio_link, route_on, millis(), &frame)) {
        send(&frame);
    }
}

void wireless_set_power(bool on)
{
    if (on == powered) {
        return;
    }
    if (on) {
        pins_off();
        uart_open();
        gpio_output(MODULE_POWER, true);
        bt_power_on(&radio_link, millis());
        powered = true;
        was_connected = false;
        auto_reconnect = true;
        last_attempt_ms = 0;
        next_saved = 0;
    } else {
        pins_off();
        powered = false;
        dac_route_bluetooth(false);
        route_on = false;
        bt_power_off(&radio_link);
    }
    enabled = on;
    save_requested = true;
}

WirelessState wireless_state(void)
{
    return (WirelessState)bt_state(&radio_link);
}

bool wireless_failed(void)
{
    return bt_pairing_failed(&radio_link);
}

void wireless_scan(void)
{
    BtFrame frame;
    auto_reconnect = false;
    if (powered && bt_scan(&radio_link, millis(), &frame)) {
        send(&frame);
    }
}

static bool list_device(int index, BtDevice *device, bool *is_saved)
{
    if (index < 0) {
        return false;
    }
    *device = (BtDevice){0};
    if (index < saved_count) {
        memcpy(device->address, saved[index].address, BT_ADDRESS_BYTES);
        memcpy(device->name, saved[index].name, sizeof device->name - 1);
        *is_saved = true;
        return true;
    }
    int skip = index - saved_count;
    for (int found = 0; found < bt_found_count(&radio_link); found++) {
        const BtDevice *candidate = bt_found(&radio_link, found);
        if (saved_index(candidate->address) >= 0) {
            continue;
        }
        if (skip-- == 0) {
            *device = *candidate;
            *is_saved = false;
            return true;
        }
    }
    return false;
}

int wireless_list_count(void)
{
    int count = saved_count;
    for (int found = 0; found < bt_found_count(&radio_link); found++) {
        count += saved_index(bt_found(&radio_link, found)->address) < 0 ? 1 : 0;
    }
    return count;
}

WirelessEntry wireless_list_entry(int index)
{
    BtDevice device;
    bool is_saved = false;
    WirelessEntry entry = {0};
    if (!list_device(index, &device, &is_saved)) {
        return entry;
    }
    memcpy(entry.name, device.name, sizeof entry.name - 1);
    entry.saved = is_saved;
    const BtDevice *connected = bt_connected_device(&radio_link);
    entry.connected = connected != NULL && same_address(connected->address, device.address);
    return entry;
}

void wireless_choose(int index)
{
    BtDevice device;
    bool is_saved = false;
    if (!powered || !list_device(index, &device, &is_saved)) {
        return;
    }
    BtFrame frame;
    const BtDevice *connected = bt_connected_device(&radio_link);
    if (connected != NULL && same_address(connected->address, device.address)) {
        auto_reconnect = false;
        if (bt_disconnect(&radio_link, millis(), &frame)) {
            send(&frame);
        }
        return;
    }
    if (bt_connect(&radio_link, &device, is_saved, millis(), &frame)) {
        send(&frame);
    }
}

bool wireless_connected_name(char *name, int capacity)
{
    const BtDevice *connected = bt_connected_device(&radio_link);
    if (connected == NULL || capacity <= 0) {
        return false;
    }
    copy_name(name, connected->name, (size_t)capacity);
    return true;
}

void wireless_import(const SavedImage *image)
{
    saved_count = image->device_count <= SAVE_MAX_DEVICES ? image->device_count : 0;
    memcpy(saved, image->devices, sizeof saved);
    for (int index = 0; index < saved_count; index++) {
        saved[index].name[SAVE_NAME_BYTES - 1] = '\0';
    }
    if (image->bluetooth_on != 0) {
        wireless_set_power(true);
    }
    save_requested = false;
}

void wireless_export(SavedImage *image)
{
    image->bluetooth_on = enabled ? 1 : 0;
    image->device_count = (uint8_t)saved_count;
    memcpy(image->devices, saved, sizeof saved);
}

bool wireless_take_save_request(void)
{
    bool wanted = save_requested;
    save_requested = false;
    return wanted;
}
