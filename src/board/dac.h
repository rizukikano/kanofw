#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum DacStatus {
    DAC_OK,
    DAC_NO_REPLY,
    DAC_NOT_READY,
    DAC_CONFIG_FAILED
} DacStatus;

enum {
    DAC_MUTED = 0xFF
};

bool dac_supports_rate(uint32_t sample_rate);
DacStatus dac_start(uint32_t sample_rate);
void dac_stop(void);
void dac_output_on(void);
void dac_set_volume_value(uint8_t value);
void dac_set_gain(bool high);
uint8_t dac_volume_for_level(uint8_t level);
uint8_t dac_device_id(void);
bool i2s_fifo_has_room(void);
void i2s_push(uint32_t word);

void i2s_start_dma(void);
void i2s_stop_dma(void);
bool i2s_take_underrun(void);

void dac_route_bluetooth(bool to_module);
