#include "usb_device.h"

enum {
    ROUTE_GET_STATUS_DEVICE = 0x8000,
    ROUTE_GET_STATUS_INTERFACE = 0x8100,
    ROUTE_GET_STATUS_ENDPOINT = 0x8200,
    ROUTE_CLEAR_FEATURE_ENDPOINT = 0x0201,
    ROUTE_SET_ADDRESS = 0x0005,
    ROUTE_GET_DESCRIPTOR = 0x8006,
    ROUTE_GET_CONFIGURATION = 0x8008,
    ROUTE_SET_CONFIGURATION = 0x0009,
    ROUTE_SET_INTERFACE = 0x010B,
    ROUTE_MSC_RESET = 0x21FF,
    ROUTE_MSC_MAX_LUN = 0xA1FE,

    DESCRIPTOR_DEVICE = 1,
    DESCRIPTOR_CONFIGURATION = 2,
    DESCRIPTOR_STRING = 3,

    FEATURE_ENDPOINT_HALT = 0,
    MAX_ADDRESS = 127,
    CONFIGURATION_COUNT = 1,
    STATUS_BYTES = 2
};

typedef struct Blob {
    const uint8_t *data;
    uint16_t length;
} Blob;

static const uint8_t device_descriptor[] = {
    18, 1, 0x00, 0x02, 0, 0, 0, USB_PACKET, 0x09, 0x12, 0x01, 0x00, 0x00, 0x01, 1, 2, 3, 1,
};

static const uint8_t configuration_descriptor[] = {
    9, 2, 32, 0, 1, 1, 0, 0x80, 50,
    9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,
    7, 5, USB_BULK_IN_ENDPOINT, 0x02, USB_PACKET, 0, 0,
    7, 5, USB_BULK_OUT_ENDPOINT, 0x02, USB_PACKET, 0, 0,
};

static const uint8_t language_descriptor[] = {4, 3, 0x09, 0x04};

static const uint8_t manufacturer_descriptor[] = {
    14, 3, 'k', 0, 'a', 0, 'n', 0, 'o', 0, 'f', 0, 'w', 0,
};

static const uint8_t product_descriptor[] = {
    16, 3, 'D', 0, 'A', 0, 'P', 0, ' ', 0, 'N', 0, 'e', 0, 'o', 0,
};

static const uint8_t serial_descriptor[] = {
    26, 3, '0', 0, '0', 0, '0', 0, '0', 0, '0', 0, '0', 0,
    '0', 0, '0', 0, '0', 0, '0', 0, '0', 0, '1', 0,
};

static const Blob string_descriptors[] = {
    {language_descriptor, sizeof language_descriptor},
    {manufacturer_descriptor, sizeof manufacturer_descriptor},
    {product_descriptor, sizeof product_descriptor},
    {serial_descriptor, sizeof serial_descriptor},
};

static const uint8_t zero_status[STATUS_BYTES];
static const uint8_t max_lun[1];
static uint8_t configuration;

UsbSetup usb_setup_parse(const uint8_t bytes[8])
{
    return (UsbSetup){
        .request_type = bytes[0],
        .request = bytes[1],
        .value = (uint16_t)(bytes[2] | bytes[3] << 8),
        .index = (uint16_t)(bytes[4] | bytes[5] << 8),
        .length = (uint16_t)(bytes[6] | bytes[7] << 8),
    };
}

static UsbReply stall(void)
{
    return (UsbReply){.kind = USB_REPLY_STALL};
}

static UsbReply acknowledge(UsbAction action, uint16_t value)
{
    return (UsbReply){.kind = USB_REPLY_ACK, .action = action, .value = value};
}

static UsbReply data(const uint8_t *bytes, uint16_t length, UsbSetup setup)
{
    return (UsbReply){.kind = USB_REPLY_DATA,
                      .data = bytes,
                      .length = length < setup.length ? length : setup.length};
}

static UsbReply get_descriptor(UsbSetup setup)
{
    uint8_t type = (uint8_t)(setup.value >> 8);
    uint8_t index = (uint8_t)setup.value;
    if (type == DESCRIPTOR_DEVICE && index == 0) {
        return data(device_descriptor, sizeof device_descriptor, setup);
    }
    if (type == DESCRIPTOR_CONFIGURATION && index == 0) {
        return data(configuration_descriptor, sizeof configuration_descriptor, setup);
    }
    if (type == DESCRIPTOR_STRING &&
        index < sizeof string_descriptors / sizeof string_descriptors[0]) {
        return data(string_descriptors[index].data, string_descriptors[index].length, setup);
    }
    return stall();
}

static UsbReply set_address(UsbSetup setup)
{
    if (setup.value > MAX_ADDRESS) {
        return stall();
    }
    return acknowledge(USB_ACTION_SET_ADDRESS, setup.value);
}

static UsbReply set_configuration(UsbSetup setup)
{
    if (setup.value > CONFIGURATION_COUNT) {
        return stall();
    }
    configuration = (uint8_t)setup.value;
    return acknowledge(USB_ACTION_CONFIGURE, setup.value);
}

static UsbReply clear_endpoint_halt(UsbSetup setup)
{
    bool known = setup.index == USB_BULK_IN_ENDPOINT || setup.index == USB_BULK_OUT_ENDPOINT;
    if (setup.value != FEATURE_ENDPOINT_HALT || !known) {
        return stall();
    }
    return acknowledge(USB_ACTION_CLEAR_HALT, setup.index);
}

static UsbReply set_interface(UsbSetup setup)
{
    if (setup.value != 0 || setup.index != 0) {
        return stall();
    }
    return acknowledge(USB_ACTION_NONE, 0);
}

static UsbReply mass_storage_request(UsbSetup setup, UsbReply accepted)
{
    if (setup.value != 0 || setup.index != 0) {
        return stall();
    }
    return accepted;
}

UsbReply usb_device_setup(UsbSetup setup)
{
    switch (setup.request_type << 8 | setup.request) {
    case ROUTE_GET_STATUS_DEVICE:
    case ROUTE_GET_STATUS_INTERFACE:
    case ROUTE_GET_STATUS_ENDPOINT:
        return data(zero_status, sizeof zero_status, setup);
    case ROUTE_CLEAR_FEATURE_ENDPOINT:
        return clear_endpoint_halt(setup);
    case ROUTE_SET_ADDRESS:
        return set_address(setup);
    case ROUTE_GET_DESCRIPTOR:
        return get_descriptor(setup);
    case ROUTE_GET_CONFIGURATION:
        return data(&configuration, 1, setup);
    case ROUTE_SET_CONFIGURATION:
        return set_configuration(setup);
    case ROUTE_SET_INTERFACE:
        return set_interface(setup);
    case ROUTE_MSC_MAX_LUN:
        return mass_storage_request(setup, data(max_lun, sizeof max_lun, setup));
    case ROUTE_MSC_RESET:
        return mass_storage_request(setup, acknowledge(USB_ACTION_MSC_RESET, 0));
    default:
        return stall();
    }
}
