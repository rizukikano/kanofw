#include <string.h>

#include "check.h"
#include "usb_device.h"

enum {
    GET_DESCRIPTOR = 6,
    DEVICE_TO_HOST = 0x80
};

static UsbSetup make_setup(uint8_t request_type, uint8_t request, uint16_t value, uint16_t index,
                           uint16_t length)
{
    return (UsbSetup){request_type, request, value, index, length};
}

static UsbReply descriptor(uint8_t type, uint8_t index, uint16_t length)
{
    return usb_device_setup(
        make_setup(DEVICE_TO_HOST, GET_DESCRIPTOR, (uint16_t)(type << 8 | index), 0, length));
}

static void expect_stall(UsbSetup setup)
{
    UsbReply reply = usb_device_setup(setup);
    CHECK_EQ(reply.kind, USB_REPLY_STALL);
    CHECK_EQ(reply.action, USB_ACTION_NONE);
}

static void expect_ack(UsbSetup setup, UsbAction action, uint16_t value)
{
    UsbReply reply = usb_device_setup(setup);
    CHECK_EQ(reply.kind, USB_REPLY_ACK);
    CHECK_EQ(reply.length, 0);
    CHECK_EQ(reply.action, action);
    CHECK_EQ(reply.value, value);
}

static void test_setup_parse(void)
{
    const uint8_t descriptor_request[8] = {0x80, 0x06, 0x00, 0x01, 0x00, 0x00, 0x12, 0x00};
    UsbSetup setup = usb_setup_parse(descriptor_request);
    CHECK_EQ(setup.request_type, 0x80);
    CHECK_EQ(setup.request, 6);
    CHECK_EQ(setup.value, 0x0100);
    CHECK_EQ(setup.index, 0);
    CHECK_EQ(setup.length, 0x12);

    const uint8_t mixed[8] = {0x21, 0xFF, 0x34, 0x12, 0x78, 0x56, 0xBC, 0x9A};
    setup = usb_setup_parse(mixed);
    CHECK_EQ(setup.request_type, 0x21);
    CHECK_EQ(setup.request, 0xFF);
    CHECK_EQ(setup.value, 0x1234);
    CHECK_EQ(setup.index, 0x5678);
    CHECK_EQ(setup.length, 0x9ABC);
}

static void test_unconfigured_at_start(void)
{
    UsbReply reply = usb_device_setup(make_setup(0x80, 8, 0, 0, 1));
    CHECK_EQ(reply.kind, USB_REPLY_DATA);
    CHECK_EQ(reply.length, 1);
    CHECK_EQ(reply.data[0], 0);
}

static void test_device_descriptor(void)
{
    UsbReply reply = descriptor(1, 0, 255);
    CHECK_EQ(reply.kind, USB_REPLY_DATA);
    CHECK_EQ(reply.length, 18);
    const uint8_t *bytes = reply.data;
    CHECK_EQ(bytes[0], 18);
    CHECK_EQ(bytes[1], 1);
    CHECK_EQ(bytes[2] | bytes[3] << 8, 0x0200);
    CHECK_EQ(bytes[4], 0);
    CHECK_EQ(bytes[7], 64);
    CHECK_EQ(bytes[8] | bytes[9] << 8, 0x1209);
    CHECK_EQ(bytes[10] | bytes[11] << 8, 0x0001);
    CHECK_EQ(bytes[12] | bytes[13] << 8, 0x0100);
    CHECK_EQ(bytes[14], 1);
    CHECK_EQ(bytes[15], 2);
    CHECK_EQ(bytes[16], 3);
    CHECK_EQ(bytes[17], 1);
}

static void test_descriptor_clamped_to_requested_length(void)
{
    UsbReply full = descriptor(1, 0, 255);
    UsbReply eight = descriptor(1, 0, 8);
    CHECK_EQ(eight.kind, USB_REPLY_DATA);
    CHECK_EQ(eight.length, 8);
    CHECK(memcmp(eight.data, full.data, 8) == 0);
    CHECK_EQ(descriptor(1, 0, 18).length, 18);
    CHECK_EQ(descriptor(1, 0, 19).length, 18);
    CHECK_EQ(descriptor(2, 0, 9).length, 9);
    CHECK_EQ(descriptor(3, 1, 2).length, 2);
}

static void test_configuration_descriptor(void)
{
    UsbReply header = descriptor(2, 0, 9);
    CHECK_EQ(header.length, 9);
    uint16_t total = (uint16_t)(header.data[2] | header.data[3] << 8);
    CHECK_EQ(total, 32);

    UsbReply reply = descriptor(2, 0, total);
    CHECK_EQ(reply.length, total);
    CHECK_EQ(descriptor(2, 0, 255).length, total);
    const uint8_t *bytes = reply.data;
    CHECK_EQ(bytes[1], 2);
    CHECK_EQ(bytes[4], 1);
    CHECK_EQ(bytes[5], 1);
    CHECK_EQ(bytes[7] & 0x80, 0x80);
    CHECK_EQ(bytes[8], 50);

    uint32_t offset = 0;
    int interfaces = 0;
    int endpoints = 0;
    bool in_endpoint = false;
    bool out_endpoint = false;
    while (offset < total) {
        uint8_t length = bytes[offset];
        CHECK(length >= 2);
        if (length < 2) {
            break;
        }
        uint8_t type = bytes[offset + 1];
        if (type == 4) {
            interfaces++;
            CHECK_EQ(length, 9);
            CHECK_EQ(bytes[offset + 2], 0);
            CHECK_EQ(bytes[offset + 3], 0);
            CHECK_EQ(bytes[offset + 4], 2);
            CHECK_EQ(bytes[offset + 5], 0x08);
            CHECK_EQ(bytes[offset + 6], 0x06);
            CHECK_EQ(bytes[offset + 7], 0x50);
        } else if (type == 5) {
            endpoints++;
            CHECK_EQ(length, 7);
            CHECK_EQ(bytes[offset + 3], 0x02);
            CHECK_EQ(bytes[offset + 4] | bytes[offset + 5] << 8, 64);
            in_endpoint = in_endpoint || bytes[offset + 2] == 0x81;
            out_endpoint = out_endpoint || bytes[offset + 2] == 0x01;
        }
        offset += length;
    }
    CHECK_EQ(offset, total);
    CHECK_EQ(interfaces, 1);
    CHECK_EQ(endpoints, 2);
    CHECK(in_endpoint);
    CHECK(out_endpoint);
}

static bool string_equals(UsbReply reply, const char *text)
{
    uint32_t count = (uint32_t)strlen(text);
    if (reply.kind != USB_REPLY_DATA || reply.length != 2 + count * 2 ||
        reply.data[0] != reply.length || reply.data[1] != 3) {
        return false;
    }
    for (uint32_t index = 0; index < count; index++) {
        if (reply.data[2 + index * 2] != (uint8_t)text[index] ||
            reply.data[3 + index * 2] != 0) {
            return false;
        }
    }
    return true;
}

static void test_string_descriptors(void)
{
    UsbReply language = descriptor(3, 0, 255);
    CHECK_EQ(language.kind, USB_REPLY_DATA);
    CHECK_EQ(language.length, 4);
    CHECK_EQ(language.data[0], 4);
    CHECK_EQ(language.data[1], 3);
    CHECK_EQ(language.data[2] | language.data[3] << 8, 0x0409);
    CHECK(string_equals(descriptor(3, 1, 255), "kanofw"));
    CHECK(string_equals(descriptor(3, 2, 255), "DAP Neo"));
    CHECK(string_equals(descriptor(3, 3, 255), "000000000001"));
    expect_stall(make_setup(DEVICE_TO_HOST, GET_DESCRIPTOR, 0x0304, 0x0409, 255));
}

static void test_unsupported_descriptors_stall(void)
{
    expect_stall(make_setup(DEVICE_TO_HOST, GET_DESCRIPTOR, 0x0600, 0, 10));
    expect_stall(make_setup(DEVICE_TO_HOST, GET_DESCRIPTOR, 0x0700, 0, 255));
    expect_stall(make_setup(DEVICE_TO_HOST, GET_DESCRIPTOR, 0x0F00, 0, 255));
    expect_stall(make_setup(DEVICE_TO_HOST, GET_DESCRIPTOR, 0x0201, 0, 255));
    expect_stall(make_setup(0x00, GET_DESCRIPTOR, 0x0100, 0, 18));
}

static void test_set_address(void)
{
    expect_ack(make_setup(0x00, 5, 9, 0, 0), USB_ACTION_SET_ADDRESS, 9);
    expect_ack(make_setup(0x00, 5, 127, 0, 0), USB_ACTION_SET_ADDRESS, 127);
    expect_stall(make_setup(0x00, 5, 128, 0, 0));
}

static void test_configuration(void)
{
    expect_ack(make_setup(0x00, 9, 1, 0, 0), USB_ACTION_CONFIGURE, 1);
    UsbReply reply = usb_device_setup(make_setup(0x80, 8, 0, 0, 1));
    CHECK_EQ(reply.kind, USB_REPLY_DATA);
    CHECK_EQ(reply.length, 1);
    CHECK_EQ(reply.data[0], 1);

    expect_stall(make_setup(0x00, 9, 2, 0, 0));
    CHECK_EQ(usb_device_setup(make_setup(0x80, 8, 0, 0, 1)).data[0], 1);

    expect_ack(make_setup(0x00, 9, 0, 0, 0), USB_ACTION_CONFIGURE, 0);
    CHECK_EQ(usb_device_setup(make_setup(0x80, 8, 0, 0, 1)).data[0], 0);
}

static void test_get_status(void)
{
    const uint8_t types[3] = {0x80, 0x81, 0x82};
    for (int index = 0; index < 3; index++) {
        UsbReply reply = usb_device_setup(make_setup(types[index], 0, 0, 0, 2));
        CHECK_EQ(reply.kind, USB_REPLY_DATA);
        CHECK_EQ(reply.length, 2);
        CHECK_EQ(reply.data[0], 0);
        CHECK_EQ(reply.data[1], 0);
    }
    CHECK_EQ(usb_device_setup(make_setup(0x80, 0, 0, 0, 1)).length, 1);
    CHECK_EQ(usb_device_setup(make_setup(0x80, 0, 0, 0, 8)).length, 2);
}

static void test_clear_halt(void)
{
    expect_ack(make_setup(0x02, 1, 0, 0x81, 0), USB_ACTION_CLEAR_HALT, 0x81);
    expect_ack(make_setup(0x02, 1, 0, 0x01, 0), USB_ACTION_CLEAR_HALT, 0x01);
    expect_stall(make_setup(0x02, 1, 0, 0x82, 0));
    expect_stall(make_setup(0x02, 1, 1, 0x81, 0));
    expect_stall(make_setup(0x00, 1, 1, 0, 0));
}

static void test_set_interface(void)
{
    expect_ack(make_setup(0x01, 11, 0, 0, 0), USB_ACTION_NONE, 0);
    expect_stall(make_setup(0x01, 11, 1, 0, 0));
    expect_stall(make_setup(0x01, 11, 0, 1, 0));
}

static void test_mass_storage_requests(void)
{
    UsbReply lun = usb_device_setup(make_setup(0xA1, 0xFE, 0, 0, 1));
    CHECK_EQ(lun.kind, USB_REPLY_DATA);
    CHECK_EQ(lun.length, 1);
    CHECK_EQ(lun.data[0], 0);
    CHECK_EQ(usb_device_setup(make_setup(0xA1, 0xFE, 0, 0, 8)).length, 1);
    expect_ack(make_setup(0x21, 0xFF, 0, 0, 0), USB_ACTION_MSC_RESET, 0);
    expect_stall(make_setup(0x21, 0xFE, 0, 0, 1));
    expect_stall(make_setup(0xA1, 0xFF, 0, 0, 0));
    expect_stall(make_setup(0xA1, 0xFE, 0, 1, 1));
}

static void test_unknown_requests_stall(void)
{
    expect_stall(make_setup(0x80, 0x99, 0, 0, 8));
    expect_stall(make_setup(0x00, 3, 1, 0, 0));
    expect_stall(make_setup(0xC0, 0x01, 0, 0, 8));
    expect_stall(make_setup(0x40, 0x01, 0, 0, 0));
}

int main(void)
{
    test_unconfigured_at_start();
    test_setup_parse();
    test_device_descriptor();
    test_descriptor_clamped_to_requested_length();
    test_configuration_descriptor();
    test_string_descriptors();
    test_unsupported_descriptors_stall();
    test_set_address();
    test_configuration();
    test_get_status();
    test_clear_halt();
    test_set_interface();
    test_mass_storage_requests();
    test_unknown_requests_stall();
    return check_report();
}
