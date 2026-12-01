#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum SdResponse {
    SD_RESPONSE_NONE,
    SD_RESPONSE_SHORT,
    SD_RESPONSE_SHORT_NO_CRC,
    SD_RESPONSE_SHORT_BUSY,
    SD_RESPONSE_LONG
} SdResponse;

typedef struct SdCommand {
    uint8_t index;
    uint32_t argument;
    SdResponse response;
    bool initialise;
} SdCommand;

typedef struct SdHost {
    bool (*command)(void *context, SdCommand command, uint32_t response[4]);
    void (*set_fast_clock)(void *context, bool fast);
    void (*set_wide_bus)(void *context, bool wide);
    void (*delay_ms)(void *context, uint32_t milliseconds);
    void *context;
} SdHost;

typedef enum SdFailure {
    SD_OK,
    SD_FAIL_RESET,
    SD_FAIL_POWER_UP,
    SD_FAIL_IDENTIFY,
    SD_FAIL_ADDRESS,
    SD_FAIL_CAPACITY,
    SD_FAIL_SELECT,
    SD_FAIL_BLOCK_LENGTH
} SdFailure;

typedef struct SdCard {
    bool version2;
    bool high_capacity;
    bool wide_bus;
    uint16_t rca;
    uint32_t sectors;
} SdCard;

SdFailure sd_identify(SdCard *card, const SdHost *host);
uint32_t sd_sectors_from_csd(const uint32_t csd[4]);
uint32_t sd_block_address(const SdCard *card, uint32_t lba);
uint32_t sd_rca_argument(const SdCard *card);
