#include <stdbool.h>
#include <string.h>

#include "check.h"
#include "sd_protocol.h"

typedef struct FakeCard {
    bool version1;
    bool high_capacity;
    bool present;
    int busy_polls;
    uint32_t csd[4];
    bool app_next;
    bool first_command_initialised;
    int commands;
    int power_polls;
    uint32_t op_cond_argument;
    bool block_length_set;
    bool wide;
    bool fast;
    bool selected;
} FakeCard;

static void set_bits(uint32_t csd[4], int high, int low, uint32_t value)
{
    for (int bit = low; bit <= high; bit++) {
        uint32_t mask = 1u << (bit % 32);
        csd[bit / 32] = (value >> (bit - low) & 1u) ? csd[bit / 32] | mask : csd[bit / 32] & ~mask;
    }
}

static bool answer_app(FakeCard *card, SdCommand command, uint32_t response[4])
{
    card->app_next = false;
    if (command.index == 41) {
        card->power_polls++;
        card->op_cond_argument = command.argument;
        if (card->busy_polls != 0) {
            card->busy_polls -= card->busy_polls > 0 ? 1 : 0;
            response[0] = 0x00FF8000u;
            return true;
        }
        bool host_supports = (command.argument & (1u << 30)) != 0;
        response[0] = 0x80FF8000u | (card->high_capacity && host_supports ? 1u << 30 : 0);
        return true;
    }
    if (command.index == 6) {
        card->wide = command.argument == 2;
        return card->selected;
    }
    return false;
}

static bool fake_command(void *context, SdCommand command, uint32_t response[4])
{
    FakeCard *card = context;
    if (card->commands++ == 0) {
        card->first_command_initialised = command.initialise && command.index == 0;
    }
    memset(response, 0, 4 * sizeof response[0]);
    if (!card->present) {
        return command.response == SD_RESPONSE_NONE;
    }
    if (card->app_next) {
        return answer_app(card, command, response);
    }
    switch (command.index) {
    case 0:
        return true;
    case 8:
        response[0] = command.argument & 0xFFFu;
        return !card->version1;
    case 55:
        card->app_next = true;
        return true;
    case 2:
        response[0] = 0xDEADBEEF;
        return true;
    case 3:
        response[0] = 0x1234u << 16;
        return true;
    case 9:
        memcpy(response, card->csd, sizeof card->csd);
        return command.argument == 0x1234u << 16;
    case 7:
        card->selected = command.argument == 0x1234u << 16;
        return card->selected;
    case 16:
        card->block_length_set = command.argument == 512;
        return true;
    default:
        return false;
    }
}

static void fake_fast(void *context, bool fast)
{
    ((FakeCard *)context)->fast = fast;
}

static void fake_wide(void *context, bool wide)
{
    (void)context;
    (void)wide;
}

static void fake_delay(void *context, uint32_t milliseconds)
{
    (void)context;
    (void)milliseconds;
}

static SdHost host_for(FakeCard *card)
{
    return (SdHost){fake_command, fake_fast, fake_wide, fake_delay, card};
}

static FakeCard sdhc_card(uint32_t c_size)
{
    FakeCard card = {.present = true, .high_capacity = true, .busy_polls = 3};
    set_bits(card.csd, 127, 126, 1);
    set_bits(card.csd, 69, 48, c_size);
    return card;
}

static FakeCard sdsc_card(bool version1, uint32_t c_size, uint32_t multiplier, uint32_t block_bits)
{
    FakeCard card = {.present = true, .version1 = version1, .busy_polls = 2};
    set_bits(card.csd, 127, 126, 0);
    set_bits(card.csd, 73, 62, c_size);
    set_bits(card.csd, 49, 47, multiplier);
    set_bits(card.csd, 83, 80, block_bits);
    return card;
}

static void sdhc_card_is_identified_as_block_addressed_with_its_capacity(void)
{
    FakeCard card = sdhc_card(61055);
    SdHost host = host_for(&card);
    SdCard result;
    CHECK_EQ(sd_identify(&result, &host), SD_OK);
    CHECK(card.first_command_initialised);
    CHECK(result.version2);
    CHECK(result.high_capacity);
    CHECK_EQ(result.sectors, 61056u * 1024u);
    CHECK_EQ(result.rca, 0x1234);
    CHECK(result.wide_bus);
    CHECK(card.fast);
    CHECK(!card.block_length_set);
    CHECK((card.op_cond_argument & (1u << 30)) != 0);
    CHECK_EQ(sd_block_address(&result, 1000), 1000);
}

static void version1_card_without_cmd8_uses_byte_addresses_and_block_length(void)
{
    FakeCard card = sdsc_card(true, 4095, 7, 9);
    SdHost host = host_for(&card);
    SdCard result;
    CHECK_EQ(sd_identify(&result, &host), SD_OK);
    CHECK(!result.version2);
    CHECK(!result.high_capacity);
    CHECK_EQ(result.sectors, 2097152u);
    CHECK(card.block_length_set);
    CHECK((card.op_cond_argument & (1u << 30)) == 0);
    CHECK_EQ(sd_block_address(&result, 3), 1536);
}

static void two_gigabyte_card_with_1024_byte_blocks_reports_sectors_of_512(void)
{
    uint32_t csd[4] = {0, 0, 0, 0};
    set_bits(csd, 73, 62, 4095);
    set_bits(csd, 49, 47, 7);
    set_bits(csd, 83, 80, 10);
    CHECK_EQ(sd_sectors_from_csd(csd), 4194304u);
}

static void version2_standard_capacity_card_stays_byte_addressed(void)
{
    FakeCard card = sdsc_card(false, 2000, 7, 9);
    card.high_capacity = false;
    SdHost host = host_for(&card);
    SdCard result;
    CHECK_EQ(sd_identify(&result, &host), SD_OK);
    CHECK(result.version2);
    CHECK(!result.high_capacity);
    CHECK(card.block_length_set);
}

static void card_that_never_finishes_powering_up_fails_after_bounded_polls(void)
{
    FakeCard card = sdhc_card(100);
    card.busy_polls = -1;
    SdHost host = host_for(&card);
    SdCard result;
    CHECK_EQ(sd_identify(&result, &host), SD_FAIL_POWER_UP);
    CHECK_EQ(card.power_polls, 100);
}

static void missing_card_fails_at_power_up(void)
{
    FakeCard card = {.present = false};
    SdHost host = host_for(&card);
    SdCard result;
    CHECK_EQ(sd_identify(&result, &host), SD_FAIL_POWER_UP);
    CHECK_EQ(result.sectors, 0);
}

static void reserved_csd_structure_reports_no_capacity(void)
{
    FakeCard card = sdhc_card(100);
    set_bits(card.csd, 127, 126, 3);
    SdHost host = host_for(&card);
    SdCard result;
    CHECK_EQ(sd_identify(&result, &host), SD_FAIL_CAPACITY);
}

int main(void)
{
    sdhc_card_is_identified_as_block_addressed_with_its_capacity();
    version1_card_without_cmd8_uses_byte_addresses_and_block_length();
    two_gigabyte_card_with_1024_byte_blocks_reports_sectors_of_512();
    version2_standard_capacity_card_stays_byte_addressed();
    card_that_never_finishes_powering_up_fails_after_bounded_polls();
    missing_card_fails_at_power_up();
    reserved_csd_structure_reports_no_capacity();
    return check_report();
}
