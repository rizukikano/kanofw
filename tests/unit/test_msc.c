#include <stdint.h>
#include <string.h>

#include "check.h"
#include "msc.h"

enum {
    DISK_SECTORS = 64,
    SECTOR = 512,
    PACKET = 64,
    NEVER = 0xFFFFFFFF,
    TRANSFER_CAPACITY = 4096,
    DRAIN_LIMIT = 400,
    CSW_BYTES = 13,
    IN_ENDPOINT = 0x81,
    OUT_ENDPOINT = 0x01
};

static Msc msc;
static uint8_t disk[DISK_SECTORS][SECTOR];
static int disk_context_marker;
static int read_calls;
static int write_calls;
static uint32_t read_lbas[DISK_SECTORS];
static uint32_t fail_read_lba;
static uint32_t fail_write_lba;
static uint8_t transfer[TRANSFER_CAPACITY];
static uint32_t transferred;
static int packet_count;
static int largest_packet;
static uint8_t outgoing[TRANSFER_CAPACITY];

static uint8_t pattern(uint32_t lba, uint32_t offset)
{
    return (uint8_t)(lba * 31 + offset * 7 + (offset >> 8) + 1);
}

static uint8_t outgoing_byte(uint32_t index)
{
    return (uint8_t)((index * 13 + 5) ^ (index >> 9));
}

static bool read_sector(void *context, uint32_t lba, uint32_t count, void *buffer)
{
    CHECK(context == &disk_context_marker);
    CHECK_EQ(count, 1);
    if (read_calls < (int)DISK_SECTORS) {
        read_lbas[read_calls] = lba;
    }
    read_calls++;
    if (lba == fail_read_lba || lba >= DISK_SECTORS) {
        return false;
    }
    memcpy(buffer, disk[lba], SECTOR);
    return true;
}

static bool write_sector(void *context, uint32_t lba, const void *buffer)
{
    CHECK(context == &disk_context_marker);
    write_calls++;
    if (lba == fail_write_lba || lba >= DISK_SECTORS) {
        return false;
    }
    memcpy(disk[lba], buffer, SECTOR);
    return true;
}

static void setup_with_sectors(uint32_t sectors)
{
    for (uint32_t lba = 0; lba < DISK_SECTORS; lba++) {
        for (uint32_t offset = 0; offset < SECTOR; offset++) {
            disk[lba][offset] = pattern(lba, offset);
        }
    }
    read_calls = 0;
    write_calls = 0;
    fail_read_lba = NEVER;
    fail_write_lba = NEVER;
    for (uint32_t index = 0; index < sizeof outgoing; index++) {
        outgoing[index] = outgoing_byte(index);
    }
    msc_init(&msc, (MscDisk){read_sector, write_sector, sectors, &disk_context_marker});
}

static void setup(void)
{
    setup_with_sectors(DISK_SECTORS);
}

static void send_command(uint32_t tag, uint32_t host_length, bool host_in, const uint8_t *command,
                         uint8_t command_length)
{
    uint8_t cbw[31] = {0x55, 0x53, 0x42, 0x43};
    for (int index = 0; index < 4; index++) {
        cbw[4 + index] = (uint8_t)(tag >> (index * 8));
        cbw[8 + index] = (uint8_t)(host_length >> (index * 8));
    }
    cbw[12] = host_in ? 0x80 : 0x00;
    cbw[14] = command_length;
    memcpy(cbw + 15, command, command_length);
    msc_receive(&msc, cbw, sizeof cbw);
}

static void send_simple(uint32_t tag, uint8_t opcode, uint32_t host_length)
{
    uint8_t command[6] = {opcode};
    send_command(tag, host_length, host_length != 0, command, sizeof command);
}

static void send_block_command(uint32_t tag, uint8_t opcode, uint32_t lba, uint16_t blocks,
                               uint32_t host_length, bool host_in)
{
    uint8_t command[10] = {opcode,
                           0,
                           (uint8_t)(lba >> 24),
                           (uint8_t)(lba >> 16),
                           (uint8_t)(lba >> 8),
                           (uint8_t)lba,
                           0,
                           (uint8_t)(blocks >> 8),
                           (uint8_t)blocks,
                           0};
    send_command(tag, host_length, host_in, command, sizeof command);
}

static void send_out(const uint8_t *data, uint32_t length, uint32_t packet_size)
{
    for (uint32_t offset = 0; offset < length; offset += packet_size) {
        uint32_t chunk = length - offset < packet_size ? length - offset : packet_size;
        msc_receive(&msc, data + offset, chunk);
    }
}

static uint32_t drain(uint32_t capacity)
{
    transferred = 0;
    packet_count = 0;
    largest_packet = 0;
    uint8_t packet[PACKET];
    uint32_t length = 0;
    for (int attempts = 0; attempts < (int)DRAIN_LIMIT; attempts++) {
        if (!msc_next_in(&msc, packet, capacity, &length)) {
            return transferred;
        }
        CHECK(length > 0 && length <= capacity);
        if (length == 0 || length > capacity || transferred + length > sizeof transfer) {
            return transferred;
        }
        memcpy(transfer + transferred, packet, length);
        transferred += length;
        packet_count++;
        largest_packet = (int)length > largest_packet ? (int)length : largest_packet;
    }
    CHECK(!"drain did not finish");
    return transferred;
}

static uint32_t read_le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 |
           (uint32_t)bytes[3] << 24;
}

static void expect_csw_at(uint32_t offset, uint32_t tag, uint32_t residue, uint8_t status)
{
    CHECK(transferred >= offset + CSW_BYTES);
    if (transferred < offset + CSW_BYTES) {
        return;
    }
    const uint8_t *csw = transfer + offset;
    CHECK_EQ(csw[0], 0x55);
    CHECK_EQ(csw[1], 0x53);
    CHECK_EQ(csw[2], 0x42);
    CHECK_EQ(csw[3], 0x53);
    CHECK_EQ(read_le32(csw + 4), tag);
    CHECK_EQ(read_le32(csw + 8), residue);
    CHECK_EQ(csw[12], status);
}

static void expect_only_csw(uint32_t tag, uint32_t residue, uint8_t status)
{
    CHECK_EQ(drain(PACKET), CSW_BYTES);
    expect_csw_at(0, tag, residue, status);
}

static void expect_stall_then_csw(uint32_t tag, uint32_t residue, uint8_t status)
{
    CHECK_EQ(drain(PACKET), 0);
    CHECK(msc_take_stall_in(&msc));
    CHECK(!msc_take_stall_in(&msc));
    CHECK_EQ(drain(PACKET), 0);
    msc_halt_cleared(&msc, OUT_ENDPOINT);
    CHECK_EQ(drain(PACKET), 0);
    msc_halt_cleared(&msc, IN_ENDPOINT);
    expect_only_csw(tag, residue, status);
    CHECK(!msc_take_stall_in(&msc));
}

static void expect_sense(uint32_t tag, uint8_t key, uint8_t code)
{
    send_simple(tag, 0x03, 18);
    CHECK_EQ(drain(PACKET), 18 + CSW_BYTES);
    CHECK_EQ(transfer[0], 0x70);
    CHECK_EQ(transfer[2], key);
    CHECK_EQ(transfer[7], 10);
    CHECK_EQ(transfer[12], code);
    CHECK_EQ(transfer[13], 0);
    expect_csw_at(18, tag, 0, 0);
}

static void test_test_unit_ready(void)
{
    setup();
    send_simple(0x11223344, 0x00, 0);
    expect_only_csw(0x11223344, 0, 0);
    send_simple(7, 0x00, 0);
    expect_only_csw(7, 0, 0);
    CHECK(!msc_ejected(&msc));
}

static void test_csw_echoes_tag_little_endian(void)
{
    setup();
    send_simple(0xA1B2C3D4, 0x00, 0);
    CHECK_EQ(drain(PACKET), CSW_BYTES);
    const uint8_t expected[4] = {0xD4, 0xC3, 0xB2, 0xA1};
    CHECK(memcmp(transfer + 4, expected, 4) == 0);
}

static void test_read_capacity(void)
{
    setup();
    send_simple(5, 0x25, 8);
    CHECK_EQ(drain(PACKET), 8 + CSW_BYTES);
    CHECK_EQ(packet_count, 2);
    const uint8_t expected[8] = {0, 0, 0, 63, 0, 0, 0x02, 0x00};
    CHECK(memcmp(transfer, expected, 8) == 0);
    expect_csw_at(8, 5, 0, 0);
}

static void test_read_format_capacities(void)
{
    setup();
    send_simple(6, 0x23, 12);
    CHECK_EQ(drain(PACKET), 12 + CSW_BYTES);
    const uint8_t expected[12] = {0, 0, 0, 8, 0, 0, 0, 64, 0x02, 0x00, 0x02, 0x00};
    CHECK(memcmp(transfer, expected, 12) == 0);
    expect_csw_at(12, 6, 0, 0);
}

static void test_inquiry(void)
{
    setup();
    uint8_t command[6] = {0x12, 0, 0, 0, 36, 0};
    send_command(9, 36, true, command, sizeof command);
    CHECK_EQ(drain(PACKET), 36 + CSW_BYTES);
    CHECK_EQ(transfer[0], 0x00);
    CHECK_EQ(transfer[1] & 0x80, 0x80);
    CHECK_EQ(transfer[3] & 0x0F, 2);
    CHECK_EQ(transfer[4], 31);
    CHECK(memcmp(transfer + 8, "kanofw  ", 8) == 0);
    CHECK(memcmp(transfer + 16, "DAP Neo SD card ", 16) == 0);
    CHECK(memcmp(transfer + 32, "0100", 4) == 0);
    expect_csw_at(36, 9, 0, 0);
}

static void test_inquiry_vital_product_data_rejected(void)
{
    setup();
    uint8_t command[6] = {0x12, 0x01, 0x80, 0, 36, 0};
    send_command(10, 36, true, command, sizeof command);
    expect_stall_then_csw(10, 36, 1);
    expect_sense(11, 5, 0x24);
}

static void test_inquiry_truncated_to_host_length(void)
{
    setup();
    send_simple(12, 0x12, 5);
    CHECK_EQ(drain(PACKET), 5 + CSW_BYTES);
    CHECK_EQ(transfer[1] & 0x80, 0x80);
    expect_csw_at(5, 12, 0, 0);
}

static void test_mode_sense(void)
{
    setup();
    send_simple(13, 0x1A, 192);
    CHECK_EQ(drain(PACKET), 4);
    CHECK_EQ(transfer[0], 3);
    CHECK_EQ(transfer[2] & 0x80, 0);
    CHECK_EQ(transfer[3], 0);
    expect_stall_then_csw(13, 188, 0);

    send_simple(14, 0x5A, 8);
    CHECK_EQ(drain(PACKET), 8 + CSW_BYTES);
    CHECK_EQ(transfer[0], 0);
    CHECK_EQ(transfer[1], 6);
    CHECK_EQ(transfer[3] & 0x80, 0);
    CHECK_EQ(transfer[6], 0);
    CHECK_EQ(transfer[7], 0);
    expect_csw_at(8, 14, 0, 0);
}

static void test_commands_without_data(void)
{
    setup();
    const uint8_t opcodes[4] = {0x1E, 0x2F, 0x35, 0x00};
    for (int index = 0; index < 4; index++) {
        send_simple((uint32_t)(100 + index), opcodes[index], 0);
        expect_only_csw((uint32_t)(100 + index), 0, 0);
    }
    CHECK_EQ(read_calls, 0);
    CHECK_EQ(write_calls, 0);
}

static void verify_read(uint32_t first_lba, uint32_t blocks, uint32_t capacity)
{
    CHECK_EQ(drain(capacity), blocks * SECTOR + CSW_BYTES);
    int mismatches = 0;
    for (uint32_t index = 0; index < blocks * SECTOR; index++) {
        if (transfer[index] != pattern(first_lba + index / SECTOR, index % SECTOR)) {
            mismatches++;
        }
    }
    CHECK_EQ(mismatches, 0);
}

static void test_read_multiple_sectors(void)
{
    setup();
    send_block_command(20, 0x28, 3, 3, 3 * SECTOR, true);
    verify_read(3, 3, PACKET);
    CHECK_EQ(packet_count, 24 + 1);
    CHECK_EQ(largest_packet, PACKET);
    expect_csw_at(3 * SECTOR, 20, 0, 0);
    CHECK_EQ(read_calls, 3);
    CHECK_EQ(read_lbas[0], 3);
    CHECK_EQ(read_lbas[1], 4);
    CHECK_EQ(read_lbas[2], 5);
}

static void test_read_with_small_in_capacity(void)
{
    setup();
    send_block_command(21, 0x28, 60, 4, 4 * SECTOR, true);
    verify_read(60, 4, 20);
    expect_csw_at(4 * SECTOR, 21, 0, 0);
    CHECK_EQ(read_calls, 4);
}

static void test_read_reads_lazily(void)
{
    setup();
    send_block_command(22, 0x28, 0, 2, 2 * SECTOR, true);
    CHECK_EQ(read_calls, 0);
    uint8_t packet[PACKET];
    uint32_t length = 0;
    CHECK(msc_next_in(&msc, packet, PACKET, &length));
    CHECK_EQ(length, 64);
    CHECK_EQ(read_calls, 1);
    for (int index = 0; index < 7; index++) {
        CHECK(msc_next_in(&msc, packet, PACKET, &length));
    }
    CHECK_EQ(read_calls, 1);
    CHECK(msc_next_in(&msc, packet, PACKET, &length));
    CHECK_EQ(read_calls, 2);
    CHECK_EQ(packet[0], pattern(1, 0));
}

static void test_read_zero_blocks(void)
{
    setup();
    send_block_command(23, 0x28, 5, 0, 0, true);
    expect_only_csw(23, 0, 0);
    CHECK_EQ(read_calls, 0);
}

static void write_and_check(uint32_t tag, uint32_t lba, uint32_t blocks, uint32_t packet_size)
{
    send_block_command(tag, 0x2A, lba, (uint16_t)blocks, blocks * SECTOR, false);
    CHECK_EQ(drain(PACKET), 0);
    send_out(outgoing, blocks * SECTOR - 1, packet_size);
    CHECK_EQ(drain(PACKET), 0);
    msc_receive(&msc, outgoing + blocks * SECTOR - 1, 1);
    expect_only_csw(tag, 0, 0);
    int mismatches = 0;
    for (uint32_t index = 0; index < blocks * SECTOR; index++) {
        if (disk[lba + index / SECTOR][index % SECTOR] != outgoing[index]) {
            mismatches++;
        }
    }
    CHECK_EQ(mismatches, 0);
}

static void test_write_multiple_sectors(void)
{
    setup();
    write_and_check(30, 10, 3, PACKET);
    CHECK_EQ(write_calls, 3);
    CHECK_EQ(read_calls, 0);
    CHECK_EQ(disk[9][0], pattern(9, 0));
    CHECK_EQ(disk[13][SECTOR - 1], pattern(13, SECTOR - 1));
}

static void test_write_with_odd_packet_sizes(void)
{
    setup();
    write_and_check(31, 40, 3, 37);
    CHECK_EQ(write_calls, 3);
    write_and_check(32, 50, 2, 61);
    CHECK_EQ(write_calls, 5);
}

static void test_write_zero_length_packet_ignored(void)
{
    setup();
    send_block_command(33, 0x2A, 2, 1, SECTOR, false);
    msc_receive(&msc, outgoing, 0);
    send_out(outgoing, SECTOR, PACKET);
    expect_only_csw(33, 0, 0);
    CHECK_EQ(write_calls, 1);
    CHECK_EQ(disk[2][100], outgoing[100]);
}

static void test_write_longer_than_command_is_consumed(void)
{
    setup();
    send_block_command(34, 0x2A, 6, 1, 2 * SECTOR, false);
    send_out(outgoing, 2 * SECTOR, PACKET);
    expect_only_csw(34, SECTOR, 0);
    CHECK_EQ(write_calls, 1);
    CHECK_EQ(disk[6][5], outgoing[5]);
    CHECK_EQ(disk[7][5], pattern(7, 5));
}

static void test_write_failure_consumes_remaining_data(void)
{
    setup();
    fail_write_lba = 11;
    send_block_command(35, 0x2A, 10, 3, 3 * SECTOR, false);
    send_out(outgoing, 3 * SECTOR - PACKET, PACKET);
    CHECK_EQ(drain(PACKET), 0);
    CHECK(!msc_take_stall_in(&msc));
    msc_receive(&msc, outgoing + 3 * SECTOR - PACKET, PACKET);
    expect_only_csw(35, 2 * SECTOR, 1);
    CHECK_EQ(write_calls, 2);
    CHECK_EQ(disk[10][17], outgoing[17]);
    CHECK_EQ(disk[11][17], pattern(11, 17));
    CHECK_EQ(disk[12][17], pattern(12, 17));
    expect_sense(36, 3, 0x0C);
}

static void test_read_failure_mid_transfer(void)
{
    setup();
    fail_read_lba = 5;
    send_block_command(37, 0x28, 3, 4, 4 * SECTOR, true);
    CHECK_EQ(drain(PACKET), 2 * SECTOR);
    CHECK_EQ(read_calls, 3);
    CHECK(transfer[2 * SECTOR - 1] == pattern(4, SECTOR - 1));
    expect_stall_then_csw(37, 2 * SECTOR, 1);
    expect_sense(38, 3, 0x11);
    CHECK_EQ(read_calls, 3);
}

static void test_read_out_of_range(void)
{
    setup();
    send_block_command(40, 0x28, 63, 2, 2 * SECTOR, true);
    expect_stall_then_csw(40, 2 * SECTOR, 1);
    expect_sense(41, 5, 0x21);
    send_block_command(42, 0x28, 64, 1, SECTOR, true);
    expect_stall_then_csw(42, SECTOR, 1);
    send_block_command(43, 0x28, 0xFFFFFFFF, 2, 2 * SECTOR, true);
    expect_stall_then_csw(43, 2 * SECTOR, 1);
    send_block_command(44, 0x28, 63, 1, SECTOR, true);
    verify_read(63, 1, PACKET);
    CHECK_EQ(read_calls, 1);
}

static void test_write_out_of_range_discards_data(void)
{
    setup();
    send_block_command(45, 0x2A, 64, 1, SECTOR, false);
    CHECK_EQ(drain(PACKET), 0);
    send_out(outgoing, SECTOR - PACKET, PACKET);
    CHECK_EQ(drain(PACKET), 0);
    CHECK(!msc_take_stall_in(&msc));
    send_out(outgoing, PACKET, PACKET);
    expect_only_csw(45, SECTOR, 1);
    CHECK_EQ(write_calls, 0);
    expect_sense(46, 5, 0x21);

    send_block_command(47, 0x2A, 62, 4, 4 * SECTOR, false);
    send_out(outgoing, 4 * SECTOR, PACKET);
    expect_only_csw(47, 4 * SECTOR, 1);
    CHECK_EQ(write_calls, 0);
    CHECK_EQ(disk[62][0], pattern(62, 0));
}

static void test_unknown_command_fails_with_sense(void)
{
    setup();
    send_simple(50, 0x9E, 0);
    expect_only_csw(50, 0, 1);
    expect_sense(51, 5, 0x20);
    expect_sense(52, 0, 0);
}

static void test_sense_survives_inquiry_and_clears_on_next_command(void)
{
    setup();
    send_simple(53, 0x9E, 0);
    expect_only_csw(53, 0, 1);
    send_simple(54, 0x12, 36);
    CHECK_EQ(drain(PACKET), 36 + CSW_BYTES);
    expect_sense(55, 5, 0x20);

    send_simple(56, 0x9E, 0);
    expect_only_csw(56, 0, 1);
    send_simple(57, 0x00, 0);
    expect_only_csw(57, 0, 0);
    expect_sense(58, 0, 0);
}

static void test_unknown_command_with_in_data_expected_stalls(void)
{
    setup();
    send_simple(59, 0x9E, 24);
    expect_stall_then_csw(59, 24, 1);
}

static void test_unknown_command_with_out_data_consumes_it(void)
{
    setup();
    uint8_t command[6] = {0x9E};
    send_command(60, 100, false, command, sizeof command);
    CHECK_EQ(drain(PACKET), 0);
    msc_receive(&msc, outgoing, PACKET);
    CHECK_EQ(drain(PACKET), 0);
    msc_receive(&msc, outgoing, 36);
    expect_only_csw(60, 100, 1);
    CHECK(!msc_take_stall_in(&msc));
}

static void test_host_expects_more_than_device_has(void)
{
    setup();
    send_simple(61, 0x12, 100);
    CHECK_EQ(drain(PACKET), 36);
    CHECK_EQ(packet_count, 1 + 0);
    expect_stall_then_csw(61, 64, 0);
}

static void test_read_with_host_length_too_short_is_phase_error(void)
{
    setup();
    send_block_command(62, 0x28, 0, 2, SECTOR, true);
    expect_stall_then_csw(62, SECTOR, 2);
    CHECK_EQ(read_calls, 0);
}

static void test_read_with_zero_host_length_is_phase_error(void)
{
    setup();
    send_block_command(63, 0x28, 0, 1, 0, true);
    expect_only_csw(63, 0, 2);
    CHECK_EQ(read_calls, 0);
}

static void test_read_with_host_sending_is_phase_error(void)
{
    setup();
    send_block_command(64, 0x28, 0, 1, SECTOR, false);
    CHECK_EQ(drain(PACKET), 0);
    send_out(outgoing, SECTOR, PACKET);
    expect_only_csw(64, SECTOR, 2);
    CHECK_EQ(read_calls, 0);
}

static void test_write_with_host_length_too_short_is_phase_error(void)
{
    setup();
    send_block_command(65, 0x2A, 8, 2, SECTOR, false);
    send_out(outgoing, SECTOR, PACKET);
    expect_only_csw(65, SECTOR, 2);
    CHECK_EQ(write_calls, 0);
    CHECK_EQ(disk[8][0], pattern(8, 0));
}

static void test_write_with_host_expecting_in_is_phase_error(void)
{
    setup();
    send_block_command(66, 0x2A, 8, 1, SECTOR, true);
    expect_stall_then_csw(66, SECTOR, 2);
    CHECK_EQ(write_calls, 0);
}

static void test_invalid_cbw_signature_stalls_until_reset(void)
{
    setup();
    uint8_t cbw[31] = {0x55, 0x53, 0x42, 0x44, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6};
    msc_receive(&msc, cbw, sizeof cbw);
    CHECK(msc_take_stall_in(&msc));
    CHECK(!msc_take_stall_in(&msc));
    CHECK_EQ(drain(PACKET), 0);
    msc_halt_cleared(&msc, IN_ENDPOINT);
    CHECK_EQ(drain(PACKET), 0);

    send_simple(70, 0x00, 0);
    CHECK_EQ(drain(PACKET), 0);
    CHECK(!msc_take_stall_in(&msc));

    msc_reset(&msc);
    CHECK(!msc_take_stall_in(&msc));
    send_simple(71, 0x00, 0);
    expect_only_csw(71, 0, 0);
}

static void test_invalid_cbw_length_stalls(void)
{
    setup();
    uint8_t cbw[31] = {0x55, 0x53, 0x42, 0x43, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 6};
    msc_receive(&msc, cbw, 30);
    CHECK(msc_take_stall_in(&msc));
    msc_reset(&msc);
    msc_receive(&msc, cbw, 31);
    expect_only_csw(1, 0, 0);
}

static void test_invalid_cbw_fields_stall(void)
{
    setup();
    uint8_t cbw[31] = {0x55, 0x53, 0x42, 0x43, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 6};
    msc_receive(&msc, cbw, sizeof cbw);
    CHECK(msc_take_stall_in(&msc));

    msc_reset(&msc);
    cbw[13] = 0;
    cbw[14] = 0;
    msc_receive(&msc, cbw, sizeof cbw);
    CHECK(msc_take_stall_in(&msc));

    msc_reset(&msc);
    cbw[14] = 17;
    msc_receive(&msc, cbw, sizeof cbw);
    CHECK(msc_take_stall_in(&msc));

    msc_reset(&msc);
    cbw[14] = 16;
    msc_receive(&msc, cbw, sizeof cbw);
    CHECK(!msc_take_stall_in(&msc));
    expect_only_csw(1, 0, 0);
}

static void test_eject(void)
{
    setup();
    CHECK(!msc_ejected(&msc));
    uint8_t command[6] = {0x1B, 0, 0, 0, 0x03, 0};
    send_command(80, 0, false, command, sizeof command);
    expect_only_csw(80, 0, 0);
    CHECK(!msc_ejected(&msc));
    command[4] = 0x01;
    send_command(81, 0, false, command, sizeof command);
    expect_only_csw(81, 0, 0);
    CHECK(!msc_ejected(&msc));
    command[4] = 0x00;
    send_command(82, 0, false, command, sizeof command);
    expect_only_csw(82, 0, 0);
    CHECK(!msc_ejected(&msc));

    command[4] = 0x02;
    send_command(83, 0, false, command, sizeof command);
    expect_only_csw(83, 0, 0);
    CHECK(msc_ejected(&msc));

    send_simple(84, 0x00, 0);
    expect_only_csw(84, 0, 1);
    expect_sense(85, 2, 0x3A);
    send_block_command(86, 0x28, 0, 1, SECTOR, true);
    expect_stall_then_csw(86, SECTOR, 1);
    expect_sense(87, 2, 0x3A);
    send_simple(88, 0x25, 8);
    expect_stall_then_csw(88, 8, 1);
    CHECK_EQ(read_calls, 0);

    msc_reset(&msc);
    CHECK(msc_ejected(&msc));
    send_simple(89, 0x12, 36);
    CHECK_EQ(drain(PACKET), 36 + CSW_BYTES);
}

static void test_empty_disk_reports_no_medium(void)
{
    setup_with_sectors(0);
    send_simple(90, 0x00, 0);
    expect_only_csw(90, 0, 1);
    expect_sense(91, 2, 0x3A);
}

static void test_reset_abandons_transfer(void)
{
    setup();
    send_block_command(92, 0x28, 0, 2, 2 * SECTOR, true);
    uint8_t packet[PACKET];
    uint32_t length = 0;
    CHECK(msc_next_in(&msc, packet, PACKET, &length));
    msc_reset(&msc);
    CHECK_EQ(drain(PACKET), 0);
    send_simple(93, 0x00, 0);
    expect_only_csw(93, 0, 0);

    send_simple(94, 0x9E, 24);
    msc_reset(&msc);
    CHECK(!msc_take_stall_in(&msc));
    CHECK_EQ(drain(PACKET), 0);
    send_simple(95, 0x00, 0);
    expect_only_csw(95, 0, 0);

    send_block_command(96, 0x2A, 20, 2, 2 * SECTOR, false);
    send_out(outgoing, SECTOR + 100, PACKET);
    msc_reset(&msc);
    send_simple(97, 0x00, 0);
    expect_only_csw(97, 0, 0);
    CHECK_EQ(write_calls, 1);
}

static void test_early_halt_clear_is_ignored(void)
{
    setup();
    send_simple(98, 0x9E, 10);
    msc_halt_cleared(&msc, IN_ENDPOINT);
    CHECK_EQ(drain(PACKET), 0);
    expect_stall_then_csw(98, 10, 1);
}

static void test_halt_clear_without_stall_changes_nothing(void)
{
    setup();
    msc_halt_cleared(&msc, IN_ENDPOINT);
    send_simple(99, 0x00, 0);
    msc_halt_cleared(&msc, IN_ENDPOINT);
    expect_only_csw(99, 0, 0);
}

static void test_command_ignored_while_status_pending(void)
{
    setup();
    send_simple(110, 0x00, 0);
    send_simple(111, 0x00, 0);
    CHECK_EQ(drain(PACKET), CSW_BYTES);
    expect_csw_at(0, 110, 0, 0);
}

int main(void)
{
    test_test_unit_ready();
    test_csw_echoes_tag_little_endian();
    test_read_capacity();
    test_read_format_capacities();
    test_inquiry();
    test_inquiry_vital_product_data_rejected();
    test_inquiry_truncated_to_host_length();
    test_mode_sense();
    test_commands_without_data();
    test_read_multiple_sectors();
    test_read_with_small_in_capacity();
    test_read_reads_lazily();
    test_read_zero_blocks();
    test_write_multiple_sectors();
    test_write_with_odd_packet_sizes();
    test_write_zero_length_packet_ignored();
    test_write_longer_than_command_is_consumed();
    test_write_failure_consumes_remaining_data();
    test_read_failure_mid_transfer();
    test_read_out_of_range();
    test_write_out_of_range_discards_data();
    test_unknown_command_fails_with_sense();
    test_sense_survives_inquiry_and_clears_on_next_command();
    test_unknown_command_with_in_data_expected_stalls();
    test_unknown_command_with_out_data_consumes_it();
    test_host_expects_more_than_device_has();
    test_read_with_host_length_too_short_is_phase_error();
    test_read_with_zero_host_length_is_phase_error();
    test_read_with_host_sending_is_phase_error();
    test_write_with_host_length_too_short_is_phase_error();
    test_write_with_host_expecting_in_is_phase_error();
    test_invalid_cbw_signature_stalls_until_reset();
    test_invalid_cbw_length_stalls();
    test_invalid_cbw_fields_stall();
    test_eject();
    test_empty_disk_reports_no_medium();
    test_reset_abandons_transfer();
    test_early_halt_clear_is_ignored();
    test_halt_clear_without_stall_changes_nothing();
    test_command_ignored_while_status_pending();
    return check_report();
}
