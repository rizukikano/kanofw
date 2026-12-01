#pragma once

#include <stdbool.h>
#include <stdint.h>

void i2c_start_bus(void);
bool i2c_dac_write(uint8_t address, uint32_t map, uint8_t value);
bool i2c_dac_read(uint8_t address, uint32_t map, uint8_t *value);
uint8_t i2c_last_stage(void);
