#include "sd_protocol.h"

#define CHECK_PATTERN 0x1AAu
#define OCR_BUSY_DONE (1u << 31)
#define OCR_HIGH_CAPACITY (1u << 30)
#define OCR_VOLTAGE_WINDOW 0x00FF8000u
#define BUS_WIDTH_4 2u

enum {
    CMD_GO_IDLE = 0,
    CMD_ALL_SEND_CID = 2,
    CMD_SEND_RELATIVE_ADDRESS = 3,
    CMD_SET_BUS_WIDTH = 6,
    CMD_SELECT_CARD = 7,
    CMD_SEND_IF_COND = 8,
    CMD_SEND_CSD = 9,
    CMD_SET_BLOCK_LENGTH = 16,
    CMD_SEND_OP_COND = 41,
    CMD_APP_COMMAND = 55,
    BLOCK_BYTES = 512,
    POWER_UP_TRIES = 100,
    POWER_UP_POLL_MS = 10
};

static bool send(const SdHost *host, uint8_t index, uint32_t argument, SdResponse response,
                 uint32_t words[4])
{
    SdCommand command = {index, argument, response, false};
    return host->command(host->context, command, words);
}

static bool send_app(const SdHost *host, uint16_t rca, uint8_t index, uint32_t argument,
                     SdResponse response, uint32_t words[4])
{
    return send(host, CMD_APP_COMMAND, (uint32_t)rca << 16, SD_RESPONSE_SHORT, words) &&
           send(host, index, argument, response, words);
}

static bool reset_card(const SdHost *host)
{
    uint32_t words[4];
    SdCommand reset = {CMD_GO_IDLE, 0, SD_RESPONSE_NONE, true};
    return host->command(host->context, reset, words);
}

static bool power_up(SdCard *card, const SdHost *host)
{
    uint32_t words[4] = {0, 0, 0, 0};
    uint32_t argument = OCR_VOLTAGE_WINDOW | (card->version2 ? OCR_HIGH_CAPACITY : 0);
    for (int attempt = 0; attempt < POWER_UP_TRIES; attempt++) {
        if (send_app(host, 0, CMD_SEND_OP_COND, argument, SD_RESPONSE_SHORT_NO_CRC, words) &&
            (words[0] & OCR_BUSY_DONE) != 0) {
            card->high_capacity = card->version2 && (words[0] & OCR_HIGH_CAPACITY) != 0;
            return true;
        }
        host->delay_ms(host->context, POWER_UP_POLL_MS);
    }
    return false;
}

static uint32_t csd_bits(const uint32_t csd[4], int high, int low)
{
    uint32_t value = 0;
    for (int bit = high; bit >= low; bit--) {
        value = value << 1 | (csd[bit / 32] >> (bit % 32) & 1u);
    }
    return value;
}

uint32_t sd_sectors_from_csd(const uint32_t csd[4])
{
    uint32_t structure = csd_bits(csd, 127, 126);
    if (structure == 1) {
        return (csd_bits(csd, 69, 48) + 1) * 1024u;
    }
    if (structure != 0) {
        return 0;
    }
    uint32_t blocks = (csd_bits(csd, 73, 62) + 1) << (csd_bits(csd, 49, 47) + 2);
    uint32_t block_length = 1u << csd_bits(csd, 83, 80);
    return (uint32_t)((uint64_t)blocks * block_length / BLOCK_BYTES);
}

static bool check_interface(SdCard *card, const SdHost *host)
{
    uint32_t words[4] = {0, 0, 0, 0};
    if (!send(host, CMD_SEND_IF_COND, CHECK_PATTERN, SD_RESPONSE_SHORT, words)) {
        card->version2 = false;
        return reset_card(host);
    }
    card->version2 = (words[0] & 0xFFFu) == CHECK_PATTERN;
    return true;
}

static SdFailure address_card(SdCard *card, const SdHost *host)
{
    uint32_t words[4];
    if (!send(host, CMD_ALL_SEND_CID, 0, SD_RESPONSE_LONG, words)) {
        return SD_FAIL_IDENTIFY;
    }
    if (!send(host, CMD_SEND_RELATIVE_ADDRESS, 0, SD_RESPONSE_SHORT, words) ||
        (words[0] >> 16) == 0) {
        return SD_FAIL_ADDRESS;
    }
    card->rca = (uint16_t)(words[0] >> 16);
    if (!send(host, CMD_SEND_CSD, sd_rca_argument(card), SD_RESPONSE_LONG, words)) {
        return SD_FAIL_CAPACITY;
    }
    card->sectors = sd_sectors_from_csd(words);
    return card->sectors != 0 ? SD_OK : SD_FAIL_CAPACITY;
}

static SdFailure configure_card(SdCard *card, const SdHost *host)
{
    uint32_t words[4];
    if (!send(host, CMD_SELECT_CARD, sd_rca_argument(card), SD_RESPONSE_SHORT_BUSY, words)) {
        return SD_FAIL_SELECT;
    }
    if (!card->high_capacity &&
        !send(host, CMD_SET_BLOCK_LENGTH, BLOCK_BYTES, SD_RESPONSE_SHORT, words)) {
        return SD_FAIL_BLOCK_LENGTH;
    }
    card->wide_bus =
        send_app(host, card->rca, CMD_SET_BUS_WIDTH, BUS_WIDTH_4, SD_RESPONSE_SHORT, words);
    host->set_wide_bus(host->context, card->wide_bus);
    host->set_fast_clock(host->context, true);
    return SD_OK;
}

SdFailure sd_identify(SdCard *card, const SdHost *host)
{
    *card = (SdCard){false, false, false, 0, 0};
    host->set_wide_bus(host->context, false);
    host->set_fast_clock(host->context, false);
    if (!reset_card(host) || !check_interface(card, host)) {
        return SD_FAIL_RESET;
    }
    if (!power_up(card, host)) {
        return SD_FAIL_POWER_UP;
    }
    SdFailure failure = address_card(card, host);
    return failure != SD_OK ? failure : configure_card(card, host);
}

uint32_t sd_block_address(const SdCard *card, uint32_t lba)
{
    return card->high_capacity ? lba : lba * BLOCK_BYTES;
}

uint32_t sd_rca_argument(const SdCard *card)
{
    return (uint32_t)card->rca << 16;
}
