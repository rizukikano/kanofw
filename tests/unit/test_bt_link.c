#include <stdint.h>
#include <string.h>

#include "bt_link.h"
#include "check.h"

static BtLink link;
static BtFrame sent;

static const uint8_t address_a[BT_ADDRESS_BYTES] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
static const uint8_t address_b[BT_ADDRESS_BYTES] = {0xA0, 0x43, 0x53, 0x00, 0x7F, 0xFF};
static const uint8_t address_c[BT_ADDRESS_BYTES] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06};

static void feed(const uint8_t *bytes, size_t count, uint32_t now)
{
    for (size_t index = 0; index < count; index++) {
        bt_receive(&link, bytes[index], now);
    }
}

static void feed_text(const char *text, uint32_t now)
{
    feed((const uint8_t *)text, strlen(text), now);
}

static size_t build_device_frame(uint8_t *out, const char *kind, const uint8_t *address,
                                 const char *name)
{
    size_t name_length = strlen(name);
    size_t payload = BT_ADDRESS_BYTES + name_length;
    size_t header = kind[1] == 'Q' ? 5 : 4;
    memcpy(out, kind, header == 5 ? 3 : 2);
    out[header - 2] = (uint8_t)('0' + payload / 10);
    out[header - 1] = (uint8_t)('0' + payload % 10);
    memcpy(out + header, address, BT_ADDRESS_BYTES);
    memcpy(out + header + BT_ADDRESS_BYTES, name, name_length);
    return header + payload;
}

static void feed_scan_result(const uint8_t *address, const char *name, uint32_t now)
{
    uint8_t frame[64];
    size_t length = build_device_frame(frame, "CS", address, name);
    feed(frame, length, now);
}

static void feed_status_connected(char status, const uint8_t *address, const char *name,
                                  uint32_t now)
{
    uint8_t frame[64];
    char kind[4] = {'C', 'Q', status, 0};
    size_t length = build_device_frame(frame, kind, address, name);
    feed(frame, length, now);
}

static void start_ready(uint32_t now)
{
    bt_power_on(&link, now);
    feed_text("CV01", now);
    bt_poll(&link, now, &sent);
}

static bool frame_is(const uint8_t *expected, size_t length)
{
    return sent.length == length && memcmp(sent.bytes, expected, length) == 0;
}

static bool simple_frame_is(char letter)
{
    const uint8_t expected[5] = {'C', (uint8_t)letter, '0', '0', 0};
    return frame_is(expected, sizeof expected);
}

static bool poll_sends(uint32_t now)
{
    memset(&sent, 0xEE, sizeof sent);
    return bt_poll(&link, now, &sent);
}

static void connect_to(const uint8_t *address, const char *name, uint32_t now)
{
    BtDevice device = {0};
    memcpy(device.address, address, BT_ADDRESS_BYTES);
    strcpy(device.name, name);
    CHECK(bt_connect(&link, &device, false, now, &sent));
    feed_text("CLOK", now);
    CHECK(poll_sends(now));
    CHECK(simple_frame_is('Q'));
    feed_status_connected('O', address, name, now);
    bt_poll(&link, now, &sent);
}

static void start_connected(void)
{
    start_ready(0);
    connect_to(address_a, "Phones", 100);
}

static void version_frame_moves_from_starting_to_ready(void)
{
    bt_power_on(&link, 1000);
    CHECK_EQ(bt_state(&link), BT_STARTING);
    feed_text("CA", 1100);
    CHECK(!poll_sends(1100));
    CHECK_EQ(bt_state(&link), BT_STARTING);
    feed_text("CV01", 1200);
    CHECK(!poll_sends(1200));
    CHECK_EQ(bt_state(&link), BT_READY);
    CHECK_EQ(bt_found_count(&link), 0);
    CHECK(bt_connected_device(&link) == NULL);
}

static void version_frame_delivered_one_byte_at_a_time_waits_for_the_last_byte(void)
{
    bt_power_on(&link, 0);
    const char *frame = "CV01";
    for (int index = 0; index < 3; index++) {
        bt_receive(&link, (uint8_t)frame[index], 10);
        bt_poll(&link, 10, &sent);
        CHECK_EQ(bt_state(&link), BT_STARTING);
    }
    bt_receive(&link, (uint8_t)frame[3], 10);
    bt_poll(&link, 10, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void power_cycle_clears_everything(void)
{
    start_connected();
    CHECK(bt_set_stream(&link, true, 200, &sent));
    bt_power_off(&link);
    CHECK_EQ(bt_state(&link), BT_OFF);
    CHECK(!bt_streaming(&link));
    CHECK(bt_connected_device(&link) == NULL);
    CHECK(!poll_sends(100000));
    feed_text("CV01", 5);
    CHECK_EQ(bt_state(&link), BT_OFF);
    bt_power_on(&link, 500);
    CHECK_EQ(bt_state(&link), BT_STARTING);
    CHECK_EQ(bt_found_count(&link), 0);
}

static void silent_module_leads_to_no_reply_after_five_seconds(void)
{
    bt_power_on(&link, 1000);
    CHECK(!poll_sends(5999));
    CHECK_EQ(bt_state(&link), BT_STARTING);
    CHECK(!poll_sends(6000));
    CHECK_EQ(bt_state(&link), BT_NO_REPLY);
    CHECK(!bt_scan(&link, 6001, &sent));
    CHECK(!poll_sends(20000));
}

static void any_frame_postpones_the_no_reply_verdict(void)
{
    bt_power_on(&link, 0);
    feed_text("CA", 4000);
    CHECK(!poll_sends(4000));
    CHECK(!poll_sends(8999));
    CHECK_EQ(bt_state(&link), BT_STARTING);
    CHECK(!poll_sends(9000));
    CHECK_EQ(bt_state(&link), BT_NO_REPLY);
}

static void found_devices_are_listed_with_names(void)
{
    start_ready(0);
    CHECK(bt_scan(&link, 10, &sent));
    feed_scan_result(address_a, "Speaker", 20);
    feed_scan_result(address_b, "Buds", 30);
    feed_scan_result(address_c, "", 31);
    CHECK(!poll_sends(40));
    CHECK_EQ(bt_state(&link), BT_SCANNING);
    CHECK_EQ(bt_found_count(&link), 2);
    CHECK(memcmp(bt_found(&link, 0)->address, address_a, BT_ADDRESS_BYTES) == 0);
    CHECK(strcmp(bt_found(&link, 0)->name, "Speaker") == 0);
    CHECK(memcmp(bt_found(&link, 1)->address, address_b, BT_ADDRESS_BYTES) == 0);
    CHECK(strcmp(bt_found(&link, 1)->name, "Buds") == 0);
    CHECK(bt_found(&link, 2) == NULL);
    CHECK(bt_found(&link, -1) == NULL);
}

static void duplicate_addresses_are_ignored(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    feed_scan_result(address_a, "Speaker", 20);
    feed_scan_result(address_a, "Other name", 21);
    feed_scan_result(address_b, "Buds", 22);
    feed_scan_result(address_a, "Speaker", 23);
    bt_poll(&link, 24, &sent);
    CHECK_EQ(bt_found_count(&link), 2);
    CHECK(strcmp(bt_found(&link, 0)->name, "Speaker") == 0);
}

static void at_most_eight_devices_are_kept(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    for (uint8_t index = 0; index < 12; index++) {
        uint8_t address[BT_ADDRESS_BYTES] = {index, 9, 9, 9, 9, 9};
        char name[3] = {(char)('a' + index), 0, 0};
        feed_scan_result(address, name, 20);
        bt_poll(&link, 20, &sent);
    }
    CHECK_EQ(bt_found_count(&link), BT_MAX_FOUND);
    CHECK_EQ(bt_found(&link, 7)->address[0], 7);
    CHECK(strcmp(bt_found(&link, 7)->name, "h") == 0);
}

static void long_names_are_truncated_to_twenty_three_characters(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    feed_scan_result(address_a, "abcdefghijklmnopqrstuvwxyz0123", 20);
    feed_scan_result(address_c, "abcdefghijklmnopqrstuvwxyz01234", 21);
    uint8_t exact[BT_ADDRESS_BYTES + 23 + 4];
    size_t length = build_device_frame(exact, "CS", address_b, "ABCDEFGHIJKLMNOPQRSTUVW");
    feed(exact, length, 22);
    bt_poll(&link, 23, &sent);
    CHECK_EQ(bt_found_count(&link), 3);
    CHECK(strcmp(bt_found(&link, 0)->name, "abcdefghijklmnopqrstuvw") == 0);
    CHECK(strcmp(bt_found(&link, 1)->name, "abcdefghijklmnopqrstuvw") == 0);
    CHECK(strcmp(bt_found(&link, 2)->name, "ABCDEFGHIJKLMNOPQRSTUVW") == 0);
    CHECK_EQ(bt_found(&link, 0)->name[BT_NAME_BYTES - 1], 0);
}

static void names_stop_at_an_embedded_terminator(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    uint8_t frame[32] = {'C', 'S', '1', '1'};
    memcpy(&frame[4], address_a, BT_ADDRESS_BYTES);
    memcpy(&frame[10], "ab\0de", 5);
    feed(frame, 15, 20);
    bt_poll(&link, 21, &sent);
    CHECK_EQ(bt_found_count(&link), 1);
    CHECK(strcmp(bt_found(&link, 0)->name, "ab") == 0);
}

static void payload_without_a_name_is_not_a_device(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    feed_scan_result(address_a, "", 20);
    feed_text("CS03abc", 20);
    bt_poll(&link, 21, &sent);
    CHECK_EQ(bt_found_count(&link), 0);
    CHECK_EQ(bt_state(&link), BT_SCANNING);
}

static void end_of_scan_marker_returns_to_ready(void)
{
    const char *markers[] = {"CSEN", "CS00", "CSxy", "CS99", "CS38"};
    for (size_t index = 0; index < sizeof markers / sizeof markers[0]; index++) {
        start_ready(0);
        bt_scan(&link, 10, &sent);
        feed_scan_result(address_a, "Speaker", 20);
        feed_text(markers[index], 30);
        bt_poll(&link, 31, &sent);
        CHECK_EQ(bt_state(&link), BT_READY);
        CHECK_EQ(bt_found_count(&link), 1);
    }
}

static void scan_error_frame_does_not_end_the_scan(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    feed_text("CSER", 20);
    bt_poll(&link, 21, &sent);
    CHECK_EQ(bt_state(&link), BT_SCANNING);
    feed_text("CSEN", 22);
    bt_poll(&link, 23, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void end_marker_outside_a_scan_changes_nothing(void)
{
    start_ready(0);
    feed_text("CSEN", 20);
    bt_poll(&link, 21, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void a_new_scan_clears_the_previous_results(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    feed_scan_result(address_a, "Speaker", 20);
    feed_text("CSEN", 21);
    bt_poll(&link, 22, &sent);
    CHECK_EQ(bt_found_count(&link), 1);
    CHECK(bt_scan(&link, 23, &sent));
    CHECK_EQ(bt_found_count(&link), 0);
    feed_scan_result(address_a, "Speaker", 24);
    bt_poll(&link, 25, &sent);
    CHECK_EQ(bt_found_count(&link), 1);
}

static void pairing_flow_reaches_connected_through_a_status_query(void)
{
    start_ready(0);
    BtDevice device = {{0x11, 0x22, 0x33, 0x44, 0x55, 0x66}, "Speaker"};
    CHECK(bt_connect(&link, &device, false, 100, &sent));
    const uint8_t expected[BT_FRAME_BYTES] = {'C', 'L', '0', '6', 0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    CHECK(frame_is(expected, sizeof expected));
    CHECK_EQ(bt_state(&link), BT_CONNECTING);
    CHECK(bt_connected_device(&link) == NULL);
    feed_text("CLOK", 200);
    CHECK(poll_sends(200));
    CHECK(simple_frame_is('Q'));
    CHECK_EQ(bt_state(&link), BT_CONNECTING);
    CHECK(bt_connected_device(&link) == NULL);
    feed_status_connected('O', address_a, "Speaker", 300);
    CHECK(!poll_sends(300));
    CHECK_EQ(bt_state(&link), BT_CONNECTED);
    const BtDevice *connected = bt_connected_device(&link);
    CHECK(connected != NULL);
    CHECK(memcmp(connected->address, address_a, BT_ADDRESS_BYTES) == 0);
    CHECK(strcmp(connected->name, "Speaker") == 0);
    CHECK(!bt_pairing_failed(&link));
}

static void reconnect_uses_the_h_command_and_a_bare_ack(void)
{
    start_ready(0);
    BtDevice device = {{0xA0, 0x43, 0x53, 0x00, 0x7F, 0xFF}, "Buds"};
    CHECK(bt_connect(&link, &device, true, 100, &sent));
    const uint8_t expected[BT_FRAME_BYTES] = {'C', 'H', '0', '6', 0xA0, 0x43, 0x53, 0x00, 0x7F, 0xFF};
    CHECK(frame_is(expected, sizeof expected));
    feed_text("CH", 200);
    CHECK(!poll_sends(200));
    CHECK(poll_sends(202));
    CHECK(simple_frame_is('Q'));
    CHECK_EQ(bt_state(&link), BT_CONNECTING);
    feed_status_connected('o', address_b, "Buds", 300);
    bt_poll(&link, 300, &sent);
    CHECK_EQ(bt_state(&link), BT_CONNECTED);
    CHECK(memcmp(bt_connected_device(&link)->address, address_b, BT_ADDRESS_BYTES) == 0);
}

static void reconnect_ack_alone_never_means_connected(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, true, 100, &sent);
    feed_text("CHOK", 200);
    CHECK(poll_sends(200));
    feed_text("CQS", 201);
    bt_poll(&link, 201, &sent);
    CHECK_EQ(bt_state(&link), BT_CONNECTING);
    CHECK(bt_connected_device(&link) == NULL);
}

static void a_status_with_a_short_payload_is_not_a_connection(void)
{
    start_ready(0);
    feed_text("CQO03abc", 10);
    feed_text("CQOxy", 10);
    bt_poll(&link, 11, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void connected_status_with_a_nameless_payload_is_accepted(void)
{
    start_ready(0);
    feed_status_connected('O', address_c, "", 10);
    bt_poll(&link, 11, &sent);
    CHECK_EQ(bt_state(&link), BT_CONNECTED);
    CHECK_EQ(bt_connected_device(&link)->name[0], 0);
}

static void connected_status_replaces_the_device_without_resetting_timers(void)
{
    start_connected();
    feed_status_connected('O', address_b, "Buds", 1000);
    bt_poll(&link, 1000, &sent);
    CHECK(memcmp(bt_connected_device(&link)->address, address_b, BT_ADDRESS_BYTES) == 0);
    CHECK(strcmp(bt_connected_device(&link)->name, "Buds") == 0);
    CHECK(poll_sends(3100));
    CHECK(simple_frame_is('Q'));
}

static void not_connected_status_returns_a_connection_to_ready(void)
{
    const char statuses[] = {'S', 'L', 'I'};
    for (size_t index = 0; index < sizeof statuses; index++) {
        start_connected();
        CHECK(bt_set_stream(&link, true, 500, &sent));
        char frame[4] = {'C', 'Q', statuses[index], 0};
        feed_text(frame, 600);
        bt_poll(&link, 601, &sent);
        CHECK_EQ(bt_state(&link), BT_READY);
        CHECK(!bt_streaming(&link));
        CHECK(bt_connected_device(&link) == NULL);
    }
}

static void other_status_characters_change_nothing(void)
{
    start_connected();
    feed_text("CQX", 600);
    feed_text("CQ", 600);
    bt_poll(&link, 601, &sent);
    CHECK_EQ(bt_state(&link), BT_CONNECTED);
    feed_text("S", 602);
    bt_poll(&link, 603, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void not_connected_status_while_connecting_keeps_connecting(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 100, &sent);
    feed_text("CQS", 200);
    bt_poll(&link, 201, &sent);
    CHECK_EQ(bt_state(&link), BT_CONNECTING);
}

static void pairing_error_fails_the_attempt(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    CHECK(bt_connect(&link, &device, false, 100, &sent));
    feed_text("CLER", 200);
    CHECK(!poll_sends(200));
    CHECK_EQ(bt_state(&link), BT_READY);
    CHECK(bt_pairing_failed(&link));
    CHECK(bt_connect(&link, &device, false, 300, &sent));
    CHECK(!bt_pairing_failed(&link));
    feed_text("CHER", 400);
    bt_poll(&link, 400, &sent);
    CHECK(bt_pairing_failed(&link));
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void module_reported_disconnect_returns_to_ready(void)
{
    start_connected();
    feed_text("CTOK", 1000);
    bt_poll(&link, 1000, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
    start_connected();
    feed_text("CT", 1000);
    feed_text("CQS", 1000);
    bt_poll(&link, 1000, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 100, &sent);
    feed_text("CTER", 200);
    bt_poll(&link, 200, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void garbage_between_frames_is_skipped(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    const uint8_t noise[] = {0x00, 0xFF, 'x', 'S', 'Q', 0x7F, 'C', 'Z', 'C', 'C'};
    feed(noise, sizeof noise, 20);
    feed_scan_result(address_a, "Speaker", 20);
    feed_text("CSEN", 20);
    bt_poll(&link, 21, &sent);
    CHECK_EQ(bt_found_count(&link), 1);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void unknown_type_letters_are_skipped_without_eating_the_next_frame(void)
{
    start_ready(0);
    feed_text("CZCQS", 10);
    feed_text("CxCV01", 10);
    bt_poll(&link, 11, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void byte_by_byte_matches_whole_buffer_delivery(void)
{
    static BtLink whole;
    static BtLink piecewise;
    uint8_t stream_one[200];
    size_t one = 0;
    const char *prefix = "xyCZ";
    memcpy(stream_one, prefix, 4);
    one += 4;
    one += build_device_frame(stream_one + one, "CS", address_a, "Speaker");
    one += build_device_frame(stream_one + one, "CS", address_b, "Buds");
    one += build_device_frame(stream_one + one, "CS", address_a, "Speaker");
    memcpy(stream_one + one, "CACSER", 6);
    one += 6;
    memcpy(stream_one + one, "CSEN", 4);
    one += 4;
    uint8_t stream_two[120];
    size_t two = 0;
    memcpy(stream_two, "CLOK", 4);
    two += 4;
    two += build_device_frame(stream_two + two, "CQO", address_c, "Third");

    BtLink *links[2] = {&whole, &piecewise};
    BtLink saved = link;
    for (int which = 0; which < 2; which++) {
        link = *links[which];
        start_ready(0);
        bt_scan(&link, 10, &sent);
        if (which == 0) {
            feed(stream_one, one, 20);
            bt_poll(&link, 20, &sent);
        } else {
            for (size_t index = 0; index < one; index++) {
                bt_receive(&link, stream_one[index], 20);
                bt_poll(&link, 20, &sent);
            }
        }
        BtDevice device = {{1, 2, 3, 4, 5, 6}, "Third"};
        memcpy(device.address, address_c, BT_ADDRESS_BYTES);
        bt_connect(&link, &device, false, 30, &sent);
        if (which == 0) {
            feed(stream_two, two, 40);
            bt_poll(&link, 40, &sent);
            bt_poll(&link, 40, &sent);
        } else {
            for (size_t index = 0; index < two; index++) {
                bt_receive(&link, stream_two[index], 40);
                bt_poll(&link, 40, &sent);
            }
        }
        *links[which] = link;
    }
    link = saved;
    CHECK_EQ(bt_state(&whole), BT_CONNECTED);
    CHECK_EQ(bt_state(&piecewise), bt_state(&whole));
    CHECK_EQ(bt_found_count(&piecewise), 2);
    CHECK_EQ(bt_found_count(&whole), 2);
    for (int index = 0; index < 2; index++) {
        CHECK(memcmp(bt_found(&whole, index), bt_found(&piecewise, index), sizeof(BtDevice)) == 0);
    }
    CHECK(memcmp(bt_connected_device(&whole), bt_connected_device(&piecewise),
                 sizeof(BtDevice)) == 0);
    CHECK(strcmp(bt_connected_device(&whole)->name, "Third") == 0);
    CHECK_EQ(whole.rx_length, piecewise.rx_length);
}

static void a_partial_frame_waits_for_the_rest_inside_the_silence_window(void)
{
    start_ready(0);
    uint8_t frame[40];
    size_t length = build_device_frame(frame, "CQO", address_a, "Speaker");
    feed(frame, length - 3, 1000);
    CHECK(!poll_sends(1001));
    CHECK_EQ(bt_state(&link), BT_READY);
    feed(frame + length - 3, 3, 1001);
    bt_poll(&link, 1002, &sent);
    CHECK_EQ(bt_state(&link), BT_CONNECTED);
    CHECK(strcmp(bt_connected_device(&link)->name, "Speaker") == 0);
}

static void a_partial_frame_is_discarded_after_the_silence_window(void)
{
    start_ready(0);
    uint8_t frame[40];
    size_t length = build_device_frame(frame, "CQO", address_a, "Speaker");
    feed(frame, length - 3, 1000);
    bt_poll(&link, 1002, &sent);
    CHECK_EQ(link.rx_length, 0);
    feed(frame + length - 3, 3, 1003);
    bt_poll(&link, 1004, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
    CHECK(bt_connected_device(&link) == NULL);
}

static void a_partial_scan_result_is_not_added_after_silence(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    uint8_t frame[40];
    size_t length = build_device_frame(frame, "CS", address_a, "Speaker");
    feed(frame, length - 1, 100);
    bt_poll(&link, 102, &sent);
    CHECK_EQ(bt_found_count(&link), 0);
    feed_scan_result(address_b, "Buds", 103);
    bt_poll(&link, 103, &sent);
    CHECK_EQ(bt_found_count(&link), 1);
}

static void stale_bytes_beyond_the_buffered_length_are_never_read(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    uint8_t first[40];
    uint8_t second[40];
    size_t length = build_device_frame(first, "CS", address_a, "Speaker");
    build_device_frame(second, "CS", address_b, "Speaker");
    feed(first, length, 20);
    bt_poll(&link, 20, &sent);
    CHECK_EQ(bt_found_count(&link), 1);
    feed(second, length - 1, 21);
    bt_poll(&link, 21, &sent);
    CHECK_EQ(bt_found_count(&link), 1);
    bt_poll(&link, 24, &sent);
    CHECK_EQ(bt_found_count(&link), 1);
    CHECK_EQ(link.rx_length, 0);
}

static void stale_bytes_never_complete_a_connected_status(void)
{
    start_ready(0);
    feed_status_connected('S', address_a, "Speaker", 20);
    bt_poll(&link, 20, &sent);
    bt_poll(&link, 30, &sent);
    uint8_t frame[40];
    size_t length = build_device_frame(frame, "CQO", address_a, "Speaker");
    feed(frame, length - 2, 40);
    bt_poll(&link, 50, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void a_bare_acknowledge_is_recognised_after_the_silence_window(void)
{
    start_ready(0);
    feed_text("CH", 100);
    CHECK(!poll_sends(101));
    CHECK(poll_sends(102));
    CHECK(simple_frame_is('Q'));
}

static void an_acknowledge_split_across_the_window_is_not_mistaken_for_a_bare_one(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 10, &sent);
    feed_text("CL", 100);
    feed_text("E", 101);
    feed_text("R", 101);
    bt_poll(&link, 102, &sent);
    CHECK(bt_pairing_failed(&link));
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void a_flood_larger_than_the_buffer_is_parsed_on_the_way_in(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    for (uint8_t index = 0; index < 20; index++) {
        uint8_t address[BT_ADDRESS_BYTES] = {index, 1, 2, 3, 4, 5};
        feed_scan_result(address, "abc", 20);
    }
    bt_poll(&link, 20, &sent);
    CHECK_EQ(bt_found_count(&link), BT_MAX_FOUND);
    for (int index = 0; index < BT_MAX_FOUND; index++) {
        CHECK_EQ(bt_found(&link, index)->address[0], index);
    }
    CHECK(link.rx_length <= BT_RX_BYTES);
}

static void a_flood_of_garbage_never_overflows_the_buffer(void)
{
    start_ready(0);
    for (int index = 0; index < 1000; index++) {
        bt_receive(&link, index % 3 == 0 ? 'C' : (uint8_t)(index & 0xFF), 20);
        CHECK(link.rx_length <= BT_RX_BYTES);
    }
    bt_poll(&link, 21, &sent);
    CHECK(link.rx_length <= BT_RX_BYTES);
}

static void declared_lengths_longer_than_the_data_never_overrun(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    feed_text("CS37abc", 20);
    bt_poll(&link, 30, &sent);
    feed_text("CQO99abc", 40);
    bt_poll(&link, 50, &sent);
    feed_text("CQO", 60);
    bt_poll(&link, 70, &sent);
    feed_text("C", 80);
    bt_poll(&link, 90, &sent);
    feed_text("CS", 100);
    bt_poll(&link, 110, &sent);
    CHECK_EQ(link.rx_length, 0);
    CHECK_EQ(bt_found_count(&link), 0);
    CHECK_EQ(bt_state(&link), BT_SCANNING);
}

static void scan_command_frames_and_transitions(void)
{
    start_ready(0);
    CHECK(bt_scan(&link, 10, &sent));
    CHECK(simple_frame_is('S'));
    CHECK_EQ(bt_state(&link), BT_SCANNING);
    CHECK(!bt_scan(&link, 11, &sent));
    CHECK(bt_stop_scan(&link, 12, &sent));
    CHECK(simple_frame_is('P'));
    CHECK_EQ(bt_state(&link), BT_READY);
    CHECK(!bt_stop_scan(&link, 13, &sent));
}

static void scan_repeats_once_after_four_seconds_without_an_answer(void)
{
    start_ready(0);
    bt_scan(&link, 100, &sent);
    CHECK(!poll_sends(1000));
    CHECK(!poll_sends(4099));
    CHECK(poll_sends(4100));
    CHECK(simple_frame_is('S'));
    CHECK(!poll_sends(4101));
    CHECK(!poll_sends(20000));
    CHECK(!poll_sends(30099));
    CHECK_EQ(bt_state(&link), BT_SCANNING);
    CHECK(poll_sends(30100));
    CHECK(simple_frame_is('P'));
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void an_answered_scan_is_not_repeated(void)
{
    start_ready(0);
    bt_scan(&link, 100, &sent);
    feed_scan_result(address_a, "Speaker", 1000);
    CHECK(!poll_sends(1000));
    CHECK(!poll_sends(4100));
    CHECK(!poll_sends(29000));
    CHECK(poll_sends(30100));
    CHECK(simple_frame_is('P'));
    CHECK_EQ(bt_state(&link), BT_READY);
    CHECK_EQ(bt_found_count(&link), 1);
}

static void connect_is_refused_outside_ready_and_scanning(void)
{
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_power_off(&link);
    CHECK(!bt_connect(&link, &device, false, 0, &sent));
    bt_power_on(&link, 0);
    CHECK(!bt_connect(&link, &device, false, 1, &sent));
    feed_text("CV01", 2);
    bt_poll(&link, 2, &sent);
    CHECK(!bt_connect(&link, NULL, false, 3, &sent));
    CHECK_EQ(bt_state(&link), BT_READY);
    CHECK(bt_connect(&link, &device, false, 4, &sent));
    CHECK(!bt_connect(&link, &device, false, 5, &sent));
    feed_status_connected('O', address_a, "Phones", 6);
    bt_poll(&link, 7, &sent);
    CHECK_EQ(bt_state(&link), BT_CONNECTED);
    CHECK(!bt_connect(&link, &device, false, 8, &sent));
}

static void connect_is_accepted_straight_from_scanning(void)
{
    start_ready(0);
    bt_scan(&link, 10, &sent);
    feed_scan_result(address_a, "Speaker", 20);
    bt_poll(&link, 20, &sent);
    CHECK(bt_connect(&link, bt_found(&link, 0), false, 30, &sent));
    CHECK_EQ(sent.bytes[1], 'L');
    CHECK(memcmp(&sent.bytes[4], address_a, BT_ADDRESS_BYTES) == 0);
    CHECK_EQ(bt_state(&link), BT_CONNECTING);
}

static void connect_repeats_once_after_four_seconds(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 1000, &sent);
    BtFrame first = sent;
    CHECK(!poll_sends(4000));
    CHECK(!poll_sends(4999));
    CHECK(poll_sends(5000));
    CHECK(sent.length == first.length && memcmp(sent.bytes, first.bytes, first.length) == 0);
    CHECK(!poll_sends(5001));
    CHECK(!poll_sends(30999));
    CHECK_EQ(bt_state(&link), BT_CONNECTING);
}

static void connect_gives_up_after_thirty_seconds_and_sends_a_disconnect(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 1000, &sent);
    poll_sends(5000);
    CHECK(poll_sends(31000));
    CHECK(simple_frame_is('T'));
    CHECK_EQ(bt_state(&link), BT_READY);
    CHECK(bt_pairing_failed(&link));
    CHECK(!poll_sends(33999));
    CHECK(poll_sends(34000));
    CHECK(simple_frame_is('Q'));
}

static void an_answer_during_connecting_suppresses_the_repeat(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 1000, &sent);
    feed_text("CA", 2000);
    CHECK(!poll_sends(2000));
    CHECK(!poll_sends(5000));
    CHECK(!poll_sends(20000));
    CHECK(poll_sends(31000));
    CHECK(simple_frame_is('T'));
}

static void a_paired_connection_attempt_polls_status_every_three_seconds(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 1000, &sent);
    CHECK(!poll_sends(3999));
    feed_text("CLOK", 4100);
    CHECK(poll_sends(4100));
    CHECK(simple_frame_is('Q'));
    CHECK(!poll_sends(7099));
    CHECK(poll_sends(7100));
    CHECK(simple_frame_is('Q'));
    CHECK(!poll_sends(10099));
    CHECK(poll_sends(10100));
    CHECK(poll_sends(31000));
    CHECK(simple_frame_is('T'));
}

static void ready_and_connected_poll_status_every_three_seconds(void)
{
    start_ready(1000);
    CHECK(!poll_sends(3999));
    CHECK(poll_sends(4000));
    CHECK(simple_frame_is('Q'));
    CHECK(!poll_sends(6999));
    CHECK(poll_sends(7000));
    CHECK(simple_frame_is('Q'));
    CHECK(!poll_sends(7001));

    start_connected();
    CHECK(!poll_sends(3099));
    CHECK(poll_sends(3100));
    CHECK(simple_frame_is('Q'));
    CHECK(!poll_sends(6099));
    CHECK(poll_sends(6100));
}

static void scanning_and_starting_do_not_poll_status(void)
{
    bt_power_on(&link, 0);
    CHECK(!poll_sends(3000));
    CHECK(!poll_sends(4999));
    feed_text("CV01", 4999);
    CHECK(!poll_sends(4999));
    CHECK(poll_sends(7999));
    bt_scan(&link, 8000, &sent);
    feed_scan_result(address_a, "Speaker", 8100);
    CHECK(!poll_sends(11100));
    CHECK(!poll_sends(14100));
}

static void a_reconnect_ack_triggers_an_immediate_query_and_resets_the_timer(void)
{
    start_ready(0);
    CHECK(!poll_sends(2000));
    feed_text("CHOK", 2500);
    CHECK(poll_sends(2500));
    CHECK(simple_frame_is('Q'));
    CHECK(!poll_sends(5499));
    CHECK(poll_sends(5500));
    CHECK(simple_frame_is('Q'));
}

static void a_status_reply_cancels_a_pending_verify(void)
{
    start_ready(0);
    feed_text("CHOK", 100);
    feed_text("CQS", 100);
    CHECK(!poll_sends(100));
    CHECK(!poll_sends(2000));
}

static void disconnect_from_connecting_returns_to_ready_with_a_frame(void)
{
    start_ready(0);
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 100, &sent);
    CHECK(bt_disconnect(&link, 200, &sent));
    CHECK(simple_frame_is('T'));
    CHECK_EQ(bt_state(&link), BT_READY);
    CHECK(!bt_pairing_failed(&link));
}

static void disconnect_from_connected_waits_for_the_module_to_report(void)
{
    start_connected();
    CHECK(bt_disconnect(&link, 600, &sent));
    CHECK(simple_frame_is('T'));
    CHECK_EQ(bt_state(&link), BT_CONNECTED);
    CHECK(!poll_sends(700));
    feed_text("CTOK", 800);
    bt_poll(&link, 800, &sent);
    CHECK_EQ(bt_state(&link), BT_READY);
}

static void disconnect_is_refused_when_nothing_is_connected(void)
{
    bt_power_on(&link, 0);
    CHECK(!bt_disconnect(&link, 1, &sent));
    feed_text("CV01", 2);
    bt_poll(&link, 2, &sent);
    CHECK(!bt_disconnect(&link, 3, &sent));
    bt_scan(&link, 4, &sent);
    CHECK(!bt_disconnect(&link, 5, &sent));
}

static void stream_frames_and_flag(void)
{
    start_connected();
    CHECK(!bt_streaming(&link));
    CHECK(bt_set_stream(&link, true, 200, &sent));
    const uint8_t on[5] = {'C', 'Y', '0', 0x1E, 0x00};
    CHECK(frame_is(on, sizeof on));
    CHECK(bt_streaming(&link));
    CHECK(bt_set_stream(&link, false, 300, &sent));
    const uint8_t off[5] = {'C', 'Y', '0', 0x00, 0x00};
    CHECK(frame_is(off, sizeof off));
    CHECK(!bt_streaming(&link));
}

static void stream_is_refused_unless_connected(void)
{
    bt_power_off(&link);
    CHECK(!bt_set_stream(&link, true, 0, &sent));
    bt_power_on(&link, 0);
    CHECK(!bt_set_stream(&link, true, 1, &sent));
    feed_text("CV01", 2);
    bt_poll(&link, 2, &sent);
    CHECK(!bt_set_stream(&link, true, 3, &sent));
    CHECK(!bt_streaming(&link));
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_connect(&link, &device, false, 4, &sent);
    CHECK(!bt_set_stream(&link, true, 5, &sent));
    CHECK(!bt_streaming(&link));
}

static void leaving_connected_by_any_route_stops_streaming(void)
{
    start_connected();
    bt_set_stream(&link, true, 200, &sent);
    feed_text("CTOK", 300);
    bt_poll(&link, 300, &sent);
    CHECK(!bt_streaming(&link));
    start_connected();
    bt_set_stream(&link, true, 200, &sent);
    feed_text("CQL", 300);
    bt_poll(&link, 300, &sent);
    CHECK(!bt_streaming(&link));
    start_connected();
    bt_set_stream(&link, true, 200, &sent);
    bt_disconnect(&link, 250, &sent);
    CHECK(bt_streaming(&link));
    feed_text("CQS", 300);
    bt_poll(&link, 300, &sent);
    CHECK(!bt_streaming(&link));
    start_connected();
    CHECK(!bt_streaming(&link));
}

static void command_frames_are_exactly_ten_or_five_bytes(void)
{
    start_ready(0);
    bt_scan(&link, 1, &sent);
    CHECK_EQ(sent.length, 5);
    bt_stop_scan(&link, 2, &sent);
    CHECK_EQ(sent.length, 5);
    BtDevice device = {{9, 8, 7, 6, 5, 4}, "Buds"};
    bt_connect(&link, &device, false, 3, &sent);
    CHECK_EQ(sent.length, BT_FRAME_BYTES);
    bt_disconnect(&link, 4, &sent);
    CHECK_EQ(sent.length, 5);
}

static uint32_t random_state = 0x2545F491u;

static uint32_t next_random(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static void feed_random_structured_frame(BtLink *target, uint32_t now)
{
    uint8_t frame[64];
    size_t length;
    switch (next_random() % 8) {
    case 0:
        length = build_device_frame(frame, "CQO", address_a, "Fuzz");
        break;
    case 1:
        length = build_device_frame(frame, "CS", address_b, "Found");
        break;
    case 2:
        memcpy(frame, "CLOK", 4);
        length = 4;
        break;
    case 3:
        memcpy(frame, "CQS", 3);
        length = 3;
        break;
    case 4:
        memcpy(frame, "CSEN", 4);
        length = 4;
        break;
    case 5:
        memcpy(frame, "CV01", 4);
        length = 4;
        break;
    case 6:
        memcpy(frame, "CTOK", 4);
        length = 4;
        break;
    default:
        memcpy(frame, "CLER", 4);
        length = 4;
        break;
    }
    for (size_t index = 0; index < length; index++) {
        bt_receive(target, frame[index], now);
    }
}

static uint8_t random_wire_byte(void)
{
    static const char letters[] = "SQTHVKLABPCOoIENRYZ";
    uint32_t pick = next_random();
    switch (pick % 8) {
    case 0:
    case 1:
    case 2:
        return 'C';
    case 3:
    case 4:
        return (uint8_t)letters[(pick >> 8) % (sizeof letters - 1)];
    case 5:
    case 6:
        return (uint8_t)('0' + (pick >> 8) % 10);
    default:
        return (uint8_t)(pick >> 8);
    }
}

typedef struct Guarded {
    uint8_t before[32];
    BtLink link;
    uint8_t after[32];
} Guarded;

static void check_invariants(const BtLink *candidate)
{
    CHECK(candidate->rx_length <= BT_RX_BYTES);
    CHECK(bt_found_count(candidate) <= BT_MAX_FOUND);
    CHECK(bt_state(candidate) <= BT_NO_REPLY);
    CHECK((bt_connected_device(candidate) != NULL) == (bt_state(candidate) == BT_CONNECTED));
    CHECK(!bt_streaming(candidate) || bt_state(candidate) == BT_CONNECTED);
    for (int index = 0; index < bt_found_count(candidate); index++) {
        CHECK_EQ(bt_found(candidate, index)->name[BT_NAME_BYTES - 1], 0);
    }
    CHECK_EQ(candidate->connected.name[BT_NAME_BYTES - 1], 0);
}

static void random_traffic_never_breaks_the_link(void)
{
    static Guarded guarded;
    memset(guarded.before, 0xA5, sizeof guarded.before);
    memset(guarded.after, 0x5A, sizeof guarded.after);
    uint32_t now = 0;
    BtFrame frame;
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_power_on(&guarded.link, now);
    for (int step = 0; step < 400000; step++) {
        uint32_t action = next_random() % 100;
        now += next_random() % 4 == 0 ? next_random() % 6000 : next_random() % 3;
        if (action < 5) {
            feed_random_structured_frame(&guarded.link, now);
        } else if (action < 70) {
            bt_receive(&guarded.link, random_wire_byte(), now);
        } else if (action < 88) {
            if (bt_poll(&guarded.link, now, &frame)) {
                CHECK(frame.length == 5 || frame.length == BT_FRAME_BYTES);
            }
        } else if (action < 90) {
            bt_scan(&guarded.link, now, &frame);
        } else if (action < 92) {
            bt_stop_scan(&guarded.link, now, &frame);
        } else if (action < 94) {
            bt_connect(&guarded.link, &device, next_random() % 2 == 0, now, &frame);
        } else if (action < 96) {
            bt_disconnect(&guarded.link, now, &frame);
        } else if (action < 98) {
            bt_set_stream(&guarded.link, next_random() % 2 == 0, now, &frame);
        } else if (next_random() % 50 == 0) {
            bt_power_on(&guarded.link, now);
        }
        check_invariants(&guarded.link);
    }
    for (size_t index = 0; index < sizeof guarded.before; index++) {
        CHECK_EQ(guarded.before[index], 0xA5);
        CHECK_EQ(guarded.after[index], 0x5A);
    }
}

static void random_traffic_reaches_every_state(void)
{
    static BtLink walker;
    int seen[BT_NO_REPLY + 1] = {0};
    uint32_t now = 0;
    BtFrame frame;
    BtDevice device = {{1, 2, 3, 4, 5, 6}, "Buds"};
    bt_power_on(&walker, now);
    for (int step = 0; step < 200000; step++) {
        now += next_random() % 3;
        uint32_t action = next_random() % 100;
        if (action < 10) {
            feed_random_structured_frame(&walker, now);
        } else if (action < 60) {
            bt_receive(&walker, random_wire_byte(), now);
        } else if (action < 80) {
            bt_poll(&walker, now, &frame);
        } else if (action < 85) {
            bt_scan(&walker, now, &frame);
        } else if (action < 90) {
            bt_connect(&walker, &device, false, now, &frame);
        } else if (action < 95) {
            bt_disconnect(&walker, now, &frame);
        } else if (next_random() % 200 == 0) {
            bt_power_on(&walker, now);
        }
        seen[bt_state(&walker)]++;
    }
    CHECK(seen[BT_STARTING] > 0);
    CHECK(seen[BT_READY] > 0);
    CHECK(seen[BT_SCANNING] > 0);
    CHECK(seen[BT_CONNECTING] > 0);
    CHECK(seen[BT_CONNECTED] > 0);
}

int main(void)
{
    version_frame_moves_from_starting_to_ready();
    version_frame_delivered_one_byte_at_a_time_waits_for_the_last_byte();
    power_cycle_clears_everything();
    silent_module_leads_to_no_reply_after_five_seconds();
    any_frame_postpones_the_no_reply_verdict();
    found_devices_are_listed_with_names();
    duplicate_addresses_are_ignored();
    at_most_eight_devices_are_kept();
    long_names_are_truncated_to_twenty_three_characters();
    names_stop_at_an_embedded_terminator();
    payload_without_a_name_is_not_a_device();
    end_of_scan_marker_returns_to_ready();
    scan_error_frame_does_not_end_the_scan();
    end_marker_outside_a_scan_changes_nothing();
    a_new_scan_clears_the_previous_results();
    pairing_flow_reaches_connected_through_a_status_query();
    reconnect_uses_the_h_command_and_a_bare_ack();
    reconnect_ack_alone_never_means_connected();
    a_status_with_a_short_payload_is_not_a_connection();
    connected_status_with_a_nameless_payload_is_accepted();
    connected_status_replaces_the_device_without_resetting_timers();
    not_connected_status_returns_a_connection_to_ready();
    other_status_characters_change_nothing();
    not_connected_status_while_connecting_keeps_connecting();
    pairing_error_fails_the_attempt();
    module_reported_disconnect_returns_to_ready();
    garbage_between_frames_is_skipped();
    unknown_type_letters_are_skipped_without_eating_the_next_frame();
    byte_by_byte_matches_whole_buffer_delivery();
    a_partial_frame_waits_for_the_rest_inside_the_silence_window();
    a_partial_frame_is_discarded_after_the_silence_window();
    a_partial_scan_result_is_not_added_after_silence();
    stale_bytes_beyond_the_buffered_length_are_never_read();
    stale_bytes_never_complete_a_connected_status();
    a_bare_acknowledge_is_recognised_after_the_silence_window();
    an_acknowledge_split_across_the_window_is_not_mistaken_for_a_bare_one();
    a_flood_larger_than_the_buffer_is_parsed_on_the_way_in();
    a_flood_of_garbage_never_overflows_the_buffer();
    declared_lengths_longer_than_the_data_never_overrun();
    scan_command_frames_and_transitions();
    scan_repeats_once_after_four_seconds_without_an_answer();
    an_answered_scan_is_not_repeated();
    connect_is_refused_outside_ready_and_scanning();
    connect_is_accepted_straight_from_scanning();
    connect_repeats_once_after_four_seconds();
    connect_gives_up_after_thirty_seconds_and_sends_a_disconnect();
    an_answer_during_connecting_suppresses_the_repeat();
    a_paired_connection_attempt_polls_status_every_three_seconds();
    ready_and_connected_poll_status_every_three_seconds();
    scanning_and_starting_do_not_poll_status();
    a_reconnect_ack_triggers_an_immediate_query_and_resets_the_timer();
    a_status_reply_cancels_a_pending_verify();
    disconnect_from_connecting_returns_to_ready_with_a_frame();
    disconnect_from_connected_waits_for_the_module_to_report();
    disconnect_is_refused_when_nothing_is_connected();
    stream_frames_and_flag();
    stream_is_refused_unless_connected();
    leaving_connected_by_any_route_stops_streaming();
    command_frames_are_exactly_ten_or_five_bytes();
    random_traffic_never_breaks_the_link();
    random_traffic_reaches_every_state();
    return check_report();
}
