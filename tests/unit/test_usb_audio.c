#include "check.h"
#include "usb_audio.h"

static UsbSetup setup(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t length)
{
    return (UsbSetup){type, request, value, index, length};
}

static void device_descriptor_is_a_full_speed_composite_free_audio_device(void)
{
    UsbAudio audio = {0};
    UsbReply reply = usb_audio_setup(&audio, setup(0x80, 6, 0x0100, 0, 64));
    CHECK_EQ(reply.kind, USB_REPLY_DATA);
    CHECK_EQ(reply.length, 18);
    CHECK_EQ(reply.data[7], 64);
    CHECK_EQ(reply.data[10] | reply.data[11] << 8, 0x0002);
    CHECK_EQ(usb_audio_setup(&audio, setup(0x80, 6, 0x0100, 0, 8)).length, 8);
}

static void configuration_descriptor_walks_cleanly_and_lists_four_formats(void)
{
    static const uint32_t RATES[4] = {48000, 48000, 44100, 44100};
    static const uint8_t BITS[4] = {16, 24, 16, 24};
    UsbAudio audio = {0};
    UsbReply reply = usb_audio_setup(&audio, setup(0x80, 6, 0x0200, 0, 1024));
    const uint8_t *data = reply.data;
    uint16_t total = (uint16_t)(data[2] | data[3] << 8);
    CHECK_EQ(reply.length, total);
    CHECK_EQ(data[4], 2);
    int alt = -1;
    int formats = 0;
    int endpoints = 0;
    int control_total = 0;
    int control_seen = 0;
    uint16_t position = 0;
    while (position < total) {
        uint8_t length = data[position];
        uint8_t type = data[position + 1];
        CHECK(length >= 2);
        if (length < 2) {
            break;
        }
        if (type == 4) {
            alt = data[position + 1 + 1] == 1 ? data[position + 3] : -1;
            if (data[position + 2] == 1) {
                CHECK_EQ(data[position + 4], data[position + 3] == 0 ? 0 : 1);
            }
        } else if (type == 0x24 && alt < 0 && data[position + 2] == 1) {
            control_total = data[position + 5] | data[position + 6] << 8;
            control_seen = length;
        } else if (type == 0x24 && alt < 0) {
            control_seen += length;
        } else if (type == 0x24 && data[position + 2] == 2 && alt >= 1 && alt <= 4) {
            CHECK_EQ(data[position + 4], 2);
            CHECK_EQ(data[position + 5], BITS[alt - 1] / 8);
            CHECK_EQ(data[position + 6], BITS[alt - 1]);
            CHECK_EQ(data[position + 7], 1);
            uint32_t rate = (uint32_t)data[position + 8] | (uint32_t)data[position + 9] << 8 |
                            (uint32_t)data[position + 10] << 16;
            CHECK_EQ(rate, RATES[alt - 1]);
            formats++;
        } else if (type == 5 && alt >= 1 && alt <= 4) {
            uint16_t packet = (uint16_t)(data[position + 4] | data[position + 5] << 8);
            CHECK_EQ(data[position + 2], 0x01);
            CHECK_EQ(data[position + 3] & 3, 1);
            CHECK_EQ(packet, (RATES[alt - 1] / 1000 + 1) * 2 * (BITS[alt - 1] / 8));
            CHECK(packet <= USB_AUDIO_MAX_PACKET);
            endpoints++;
        }
        position = (uint16_t)(position + length);
    }
    CHECK_EQ(position, total);
    CHECK_EQ(formats, 4);
    CHECK_EQ(endpoints, 4);
    CHECK_EQ(control_seen, control_total);
}

static void choosing_an_alternate_setting_starts_and_stops_the_stream(void)
{
    UsbAudio audio = {0};
    UsbAudioFormat format;
    CHECK(!usb_audio_format(&audio, &format));
    UsbReply reply = usb_audio_setup(&audio, setup(0x01, 11, 2, 1, 0));
    CHECK_EQ(reply.kind, USB_REPLY_ACK);
    CHECK_EQ(reply.action, USB_ACTION_STREAM);
    CHECK(usb_audio_format(&audio, &format));
    CHECK_EQ(format.rate, 48000);
    CHECK_EQ(format.bits, 24);
    reply = usb_audio_setup(&audio, setup(0x81, 10, 0, 1, 1));
    CHECK_EQ(reply.data[0], 2);
    CHECK_EQ(usb_audio_setup(&audio, setup(0x81, 10, 0, 0, 1)).data[0], 0);
    usb_audio_setup(&audio, setup(0x01, 11, 3, 1, 0));
    CHECK(usb_audio_format(&audio, &format));
    CHECK_EQ(format.rate, 44100);
    CHECK_EQ(format.bits, 16);
    CHECK_EQ(usb_audio_setup(&audio, setup(0x01, 11, 5, 1, 0)).kind, USB_REPLY_STALL);
    CHECK_EQ(usb_audio_setup(&audio, setup(0x01, 11, 1, 0, 0)).kind, USB_REPLY_STALL);
    CHECK_EQ(usb_audio_setup(&audio, setup(0x01, 11, 0, 0, 0)).kind, USB_REPLY_ACK);
    CHECK(usb_audio_format(&audio, &format));
    usb_audio_setup(&audio, setup(0x01, 11, 0, 1, 0));
    CHECK(!usb_audio_format(&audio, &format));
}

static void configuring_or_a_bus_reset_stops_the_stream_and_other_requests_still_work(void)
{
    UsbAudio audio = {0};
    UsbAudioFormat format;
    usb_audio_setup(&audio, setup(0x01, 11, 1, 1, 0));
    UsbReply reply = usb_audio_setup(&audio, setup(0x00, 9, 1, 0, 0));
    CHECK_EQ(reply.action, USB_ACTION_CONFIGURE);
    CHECK(!usb_audio_format(&audio, &format));
    usb_audio_setup(&audio, setup(0x01, 11, 1, 1, 0));
    usb_audio_reset(&audio);
    CHECK(!usb_audio_format(&audio, &format));
    reply = usb_audio_setup(&audio, setup(0x00, 5, 9, 0, 0));
    CHECK_EQ(reply.action, USB_ACTION_SET_ADDRESS);
    CHECK_EQ(reply.value, 9);
    CHECK_EQ(usb_audio_setup(&audio, setup(0x80, 6, 0x0302, 0x0409, 64)).kind, USB_REPLY_DATA);
}

static void packets_unpack_to_signed_samples_per_channel(void)
{
    int32_t left[8];
    int32_t right[8];
    static const uint8_t SIXTEEN[] = {0x01, 0x00, 0xFF, 0xFF, 0x00, 0x80, 0xFF, 0x7F, 0x34};
    CHECK_EQ(usb_audio_unpack((UsbAudioFormat){48000, 16}, SIXTEEN, sizeof SIXTEEN, left, right, 8), 2);
    CHECK_EQ(left[0], 1);
    CHECK_EQ(right[0], -1);
    CHECK_EQ(left[1], -32768);
    CHECK_EQ(right[1], 32767);
    static const uint8_t TWENTY_FOUR[] = {0x00, 0x00, 0x80, 0xFF, 0xFF, 0x7F,
                                          0x56, 0x34, 0x12, 0xFE, 0xFF, 0xFF};
    CHECK_EQ(usb_audio_unpack((UsbAudioFormat){44100, 24}, TWENTY_FOUR, sizeof TWENTY_FOUR, left,
                              right, 8), 2);
    CHECK_EQ(left[0], -8388608);
    CHECK_EQ(right[0], 8388607);
    CHECK_EQ(left[1], 0x123456);
    CHECK_EQ(right[1], -2);
    left[1] = 77;
    CHECK_EQ(usb_audio_unpack((UsbAudioFormat){44100, 24}, TWENTY_FOUR, sizeof TWENTY_FOUR, left,
                              right, 1), 1);
    CHECK_EQ(left[1], 77);
    CHECK_EQ(usb_audio_unpack((UsbAudioFormat){48000, 16}, SIXTEEN, 3, left, right, 8), 0);
}

static void drift_correction_keeps_the_buffer_near_its_target(void)
{
    CHECK_EQ(usb_audio_target_frames(48000), 960);
    CHECK_EQ(usb_audio_correction(960, 48000), 0);
    CHECK_EQ(usb_audio_correction(1440, 48000), 0);
    CHECK_EQ(usb_audio_correction(1441, 48000), -1);
    CHECK_EQ(usb_audio_correction(480, 48000), 0);
    CHECK_EQ(usb_audio_correction(479, 48000), 1);
    CHECK_EQ(usb_audio_correction(0, 44100), 1);
}

int main(void)
{
    device_descriptor_is_a_full_speed_composite_free_audio_device();
    configuration_descriptor_walks_cleanly_and_lists_four_formats();
    choosing_an_alternate_setting_starts_and_stops_the_stream();
    configuring_or_a_bus_reset_stops_the_stream_and_other_requests_still_work();
    packets_unpack_to_signed_samples_per_channel();
    drift_correction_keeps_the_buffer_near_its_target();
    return check_report();
}
