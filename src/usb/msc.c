#include "msc.h"

#include <string.h>

#include "usb_device.h"

#define CBW_SIGNATURE 0x43425355u
#define CSW_SIGNATURE 0x53425355u

enum {
    CBW_BYTES = 31,
    CBW_COMMAND_OFFSET = 15,
    CBW_COMMAND_MAX = 16,
    CBW_DIRECTION_IN = 0x80,
    CBW_LUN_MASK = 0x0F,
    CSW_BYTES = 13,

    STATUS_PASSED = 0,
    STATUS_FAILED = 1,
    STATUS_PHASE_ERROR = 2,

    OP_TEST_UNIT_READY = 0x00,
    OP_REQUEST_SENSE = 0x03,
    OP_INQUIRY = 0x12,
    OP_MODE_SENSE_6 = 0x1A,
    OP_START_STOP_UNIT = 0x1B,
    OP_PREVENT_ALLOW_REMOVAL = 0x1E,
    OP_READ_FORMAT_CAPACITIES = 0x23,
    OP_READ_CAPACITY = 0x25,
    OP_READ_10 = 0x28,
    OP_WRITE_10 = 0x2A,
    OP_VERIFY_10 = 0x2F,
    OP_SYNCHRONIZE_CACHE = 0x35,
    OP_MODE_SENSE_10 = 0x5A,

    KEY_NOT_READY = 2,
    KEY_MEDIUM_ERROR = 3,
    KEY_ILLEGAL_REQUEST = 5,
    CODE_WRITE_ERROR = 0x0C,
    CODE_READ_ERROR = 0x11,
    CODE_INVALID_OPCODE = 0x20,
    CODE_LBA_OUT_OF_RANGE = 0x21,
    CODE_INVALID_FIELD = 0x24,
    CODE_MEDIUM_NOT_PRESENT = 0x3A,

    SENSE_BYTES = 18,
    SENSE_RESPONSE_CODE = 0x70,
    SENSE_ADDITIONAL_LENGTH = 10,
    INQUIRY_BYTES = 36,
    INQUIRY_REMOVABLE = 0x80,
    INQUIRY_VERSION = 0x04,
    INQUIRY_RESPONSE_FORMAT = 0x02,
    FORMATTED_MEDIA = 0x02,
    START_STOP_LOAD_EJECT = 0x02,
    START_STOP_START = 0x01
};

typedef enum State {
    STATE_WAIT_CBW,
    STATE_DATA_IN,
    STATE_DATA_OUT,
    STATE_STATUS,
    STATE_STALL_IN,
    STATE_DEAD
} State;

typedef enum Direction {
    DIRECTION_NONE,
    DIRECTION_TO_HOST,
    DIRECTION_FROM_HOST
} Direction;

typedef struct Plan {
    Direction direction;
    uint32_t length;
    bool buffered;
} Plan;

_Static_assert(sizeof(Msc) <= 1100, "Msc must stay small");

static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 |
           (uint32_t)bytes[3] << 24;
}

static uint32_t be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 |
           (uint32_t)bytes[3];
}

static uint32_t be16(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 8 | (uint32_t)bytes[1];
}

static void put_le32(uint8_t *bytes, uint32_t value)
{
    for (int index = 0; index < 4; index++) {
        bytes[index] = (uint8_t)(value >> (index * 8));
    }
}

static void put_be32(uint8_t *bytes, uint32_t value)
{
    for (int index = 0; index < 4; index++) {
        bytes[index] = (uint8_t)(value >> (24 - index * 8));
    }
}

static bool media_present(const Msc *msc)
{
    return !msc->ejected && msc->disk.sectors > 0;
}

static void request_stall(Msc *msc)
{
    msc->state = STATE_STALL_IN;
    msc->stall_pending = true;
}

static void finish_in(Msc *msc)
{
    if (msc->host_left > 0) {
        request_stall(msc);
    } else {
        msc->state = STATE_STATUS;
    }
}

static void enter_data_phase(Msc *msc)
{
    if (!msc->host_in) {
        msc->state = msc->host_left > 0 ? STATE_DATA_OUT : STATE_STATUS;
    } else if (msc->data_left > 0) {
        msc->state = STATE_DATA_IN;
    } else {
        finish_in(msc);
    }
}

static void set_failure(Msc *msc, uint8_t key, uint8_t code)
{
    msc->status = STATUS_FAILED;
    msc->sense_key = key;
    msc->sense_code = code;
}

static Plan passed(void)
{
    return (Plan){.direction = DIRECTION_NONE};
}

static Plan fail(Msc *msc, uint8_t key, uint8_t code)
{
    set_failure(msc, key, code);
    return passed();
}

static Plan reply(Msc *msc, const uint8_t *bytes, uint32_t length)
{
    memcpy(msc->sector, bytes, length);
    return (Plan){.direction = DIRECTION_TO_HOST, .length = length, .buffered = true};
}

static Plan inquiry(Msc *msc, const uint8_t *command)
{
    if ((command[1] & 1) != 0 || command[2] != 0) {
        return fail(msc, KEY_ILLEGAL_REQUEST, CODE_INVALID_FIELD);
    }
    uint8_t data[INQUIRY_BYTES] = {0, INQUIRY_REMOVABLE, INQUIRY_VERSION, INQUIRY_RESPONSE_FORMAT,
                                   INQUIRY_BYTES - 5};
    memcpy(data + 8, "neofw   ", 8);
    memcpy(data + 16, "DAP Neo SD card ", 16);
    memcpy(data + 32, "0100", 4);
    return reply(msc, data, sizeof data);
}

static Plan request_sense(Msc *msc)
{
    uint8_t data[SENSE_BYTES] = {SENSE_RESPONSE_CODE, 0, msc->sense_key, 0, 0, 0, 0,
                                 SENSE_ADDITIONAL_LENGTH};
    data[12] = msc->sense_code;
    msc->sense_key = 0;
    msc->sense_code = 0;
    return reply(msc, data, sizeof data);
}

static Plan mode_sense_6(Msc *msc)
{
    const uint8_t data[4] = {3, 0, 0, 0};
    return reply(msc, data, sizeof data);
}

static Plan mode_sense_10(Msc *msc)
{
    const uint8_t data[8] = {0, 6, 0, 0, 0, 0, 0, 0};
    return reply(msc, data, sizeof data);
}

static Plan read_capacity(Msc *msc)
{
    uint8_t data[8];
    put_be32(data, msc->disk.sectors - 1);
    put_be32(data + 4, MSC_SECTOR_BYTES);
    return reply(msc, data, sizeof data);
}

static Plan read_format_capacities(Msc *msc)
{
    uint8_t data[12] = {0, 0, 0, 8};
    put_be32(data + 4, msc->disk.sectors);
    data[8] = FORMATTED_MEDIA;
    data[10] = MSC_SECTOR_BYTES >> 8;
    return reply(msc, data, sizeof data);
}

static Plan start_stop_unit(Msc *msc, const uint8_t *command)
{
    if ((command[4] & (START_STOP_LOAD_EJECT | START_STOP_START)) == START_STOP_LOAD_EJECT) {
        msc->ejected = true;
    }
    return passed();
}

static Plan block_transfer(Msc *msc, const uint8_t *command, Direction direction)
{
    uint32_t lba = be32(command + 2);
    uint32_t blocks = be16(command + 7);
    if (blocks == 0) {
        return passed();
    }
    if (lba >= msc->disk.sectors || blocks > msc->disk.sectors - lba) {
        return fail(msc, KEY_ILLEGAL_REQUEST, CODE_LBA_OUT_OF_RANGE);
    }
    msc->lba = lba;
    return (Plan){.direction = direction, .length = blocks * MSC_SECTOR_BYTES};
}

static bool needs_media(uint8_t opcode)
{
    switch (opcode) {
    case OP_TEST_UNIT_READY:
    case OP_READ_FORMAT_CAPACITIES:
    case OP_READ_CAPACITY:
    case OP_READ_10:
    case OP_WRITE_10:
    case OP_VERIFY_10:
    case OP_SYNCHRONIZE_CACHE:
        return true;
    default:
        return false;
    }
}

static Plan execute(Msc *msc, const uint8_t *command)
{
    uint8_t opcode = command[0];
    if (opcode != OP_INQUIRY && opcode != OP_REQUEST_SENSE) {
        msc->sense_key = 0;
        msc->sense_code = 0;
    }
    if (needs_media(opcode) && !media_present(msc)) {
        return fail(msc, KEY_NOT_READY, CODE_MEDIUM_NOT_PRESENT);
    }
    switch (opcode) {
    case OP_TEST_UNIT_READY:
    case OP_PREVENT_ALLOW_REMOVAL:
    case OP_VERIFY_10:
    case OP_SYNCHRONIZE_CACHE:
        return passed();
    case OP_REQUEST_SENSE:
        return request_sense(msc);
    case OP_INQUIRY:
        return inquiry(msc, command);
    case OP_MODE_SENSE_6:
        return mode_sense_6(msc);
    case OP_MODE_SENSE_10:
        return mode_sense_10(msc);
    case OP_START_STOP_UNIT:
        return start_stop_unit(msc, command);
    case OP_READ_FORMAT_CAPACITIES:
        return read_format_capacities(msc);
    case OP_READ_CAPACITY:
        return read_capacity(msc);
    case OP_READ_10:
        return block_transfer(msc, command, DIRECTION_TO_HOST);
    case OP_WRITE_10:
        return block_transfer(msc, command, DIRECTION_FROM_HOST);
    default:
        return fail(msc, KEY_ILLEGAL_REQUEST, CODE_INVALID_OPCODE);
    }
}

static void plan_transfer(Msc *msc, Plan plan)
{
    msc->data_left = 0;
    if (plan.direction == DIRECTION_NONE) {
        return;
    }
    bool direction_matches = (plan.direction == DIRECTION_TO_HOST) == msc->host_in;
    if (plan.buffered && plan.length > msc->host_left) {
        plan.length = msc->host_left;
    }
    if (!direction_matches || msc->host_left == 0 || plan.length > msc->host_left) {
        msc->status = STATUS_PHASE_ERROR;
        return;
    }
    msc->data_left = plan.length;
    if (plan.buffered) {
        msc->filled = (uint16_t)plan.length;
    }
}

static bool valid_cbw(const uint8_t *packet, uint32_t length)
{
    return length == CBW_BYTES && le32(packet) == CBW_SIGNATURE &&
           (packet[13] & CBW_LUN_MASK) == 0 && packet[14] >= 1 && packet[14] <= CBW_COMMAND_MAX;
}

static void start_command(Msc *msc, const uint8_t *cbw)
{
    msc->tag = le32(cbw + 4);
    msc->host_left = le32(cbw + 8);
    msc->residue = msc->host_left;
    msc->host_in = (cbw[12] & CBW_DIRECTION_IN) != 0;
    msc->status = STATUS_PASSED;
    msc->position = 0;
    msc->filled = 0;
    plan_transfer(msc, execute(msc, cbw + CBW_COMMAND_OFFSET));
    enter_data_phase(msc);
}

static void receive_cbw(Msc *msc, const uint8_t *packet, uint32_t length)
{
    if (!valid_cbw(packet, length)) {
        msc->state = STATE_DEAD;
        msc->stall_pending = true;
        return;
    }
    start_command(msc, packet);
}

static void commit_sector(Msc *msc)
{
    if (msc->disk.write(msc->disk.context, msc->lba, msc->sector)) {
        msc->lba++;
        msc->residue -= MSC_SECTOR_BYTES;
    } else {
        set_failure(msc, KEY_MEDIUM_ERROR, CODE_WRITE_ERROR);
        msc->data_left = 0;
    }
    msc->position = 0;
}

static void receive_data(Msc *msc, const uint8_t *packet, uint32_t length)
{
    if (length > msc->host_left) {
        length = msc->host_left;
    }
    msc->host_left -= length;
    while (length > 0 && msc->data_left > 0) {
        uint32_t chunk = MSC_SECTOR_BYTES - msc->position;
        chunk = chunk < length ? chunk : length;
        memcpy(msc->sector + msc->position, packet, chunk);
        msc->position = (uint16_t)(msc->position + chunk);
        msc->data_left -= chunk;
        packet += chunk;
        length -= chunk;
        if (msc->position == MSC_SECTOR_BYTES) {
            commit_sector(msc);
        }
    }
    if (msc->host_left == 0) {
        msc->state = STATE_STATUS;
    }
}

void msc_init(Msc *msc, MscDisk disk)
{
    *msc = (Msc){.disk = disk};
}

void msc_reset(Msc *msc)
{
    *msc = (Msc){.disk = msc->disk, .ejected = msc->ejected};
}

void msc_receive(Msc *msc, const uint8_t *packet, uint32_t length)
{
    if (length == 0) {
        return;
    }
    if (msc->state == STATE_WAIT_CBW) {
        receive_cbw(msc, packet, length);
    } else if (msc->state == STATE_DATA_OUT) {
        receive_data(msc, packet, length);
    }
}

static bool fill_sector(Msc *msc)
{
    if (!msc->disk.read(msc->disk.context, msc->lba, 1, msc->sector)) {
        set_failure(msc, KEY_MEDIUM_ERROR, CODE_READ_ERROR);
        msc->data_left = 0;
        finish_in(msc);
        return false;
    }
    msc->lba++;
    msc->position = 0;
    msc->filled = MSC_SECTOR_BYTES;
    return true;
}

static bool send_status(Msc *msc, uint8_t *out, uint32_t capacity, uint32_t *length)
{
    if (capacity < CSW_BYTES) {
        return false;
    }
    put_le32(out, CSW_SIGNATURE);
    put_le32(out + 4, msc->tag);
    put_le32(out + 8, msc->residue);
    out[12] = msc->status;
    *length = CSW_BYTES;
    msc->state = STATE_WAIT_CBW;
    return true;
}

bool msc_next_in(Msc *msc, uint8_t *out, uint32_t capacity, uint32_t *length)
{
    if (msc->state == STATE_STATUS) {
        return send_status(msc, out, capacity, length);
    }
    if (msc->state != STATE_DATA_IN || capacity == 0) {
        return false;
    }
    if (msc->position == msc->filled && !fill_sector(msc)) {
        return false;
    }
    uint32_t chunk = (uint32_t)(msc->filled - msc->position);
    chunk = chunk < capacity ? chunk : capacity;
    memcpy(out, msc->sector + msc->position, chunk);
    msc->position = (uint16_t)(msc->position + chunk);
    msc->data_left -= chunk;
    msc->host_left -= chunk;
    msc->residue -= chunk;
    if (msc->data_left == 0) {
        finish_in(msc);
    }
    *length = chunk;
    return true;
}

bool msc_take_stall_in(Msc *msc)
{
    bool pending = msc->stall_pending;
    msc->stall_pending = false;
    return pending;
}

void msc_halt_cleared(Msc *msc, uint8_t endpoint)
{
    if (endpoint == USB_BULK_IN_ENDPOINT && msc->state == STATE_STALL_IN && !msc->stall_pending) {
        msc->state = STATE_STATUS;
    }
}

bool msc_ejected(const Msc *msc)
{
    return msc->ejected;
}
