#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sd_protocol.h"

typedef struct SdStatus {
    bool present;
    SdFailure failure;
    SdCard card;
} SdStatus;

SdStatus sdmmc_start(void);
bool sdmmc_read(void *context, uint32_t lba, uint32_t count, void *buffer);
bool sdmmc_write(void *context, uint32_t lba, const void *buffer);
