#pragma once

#include <stdint.h>

void timing_init(void);
uint32_t timing_core_mhz(void);
uint32_t timing_pclk_hz(void);
void timing_set_core_mhz(uint32_t mhz);
void delay_us(uint32_t microseconds);
void delay_ms(uint32_t milliseconds);
uint32_t millis(void);
uint32_t micros(void);
