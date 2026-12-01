#pragma once

#include <stdint.h>

uint32_t playback_memory_needed(void);
void playback_set_memory(void *area, uint32_t bytes);
void playback_service(void);
void playback_dropouts(uint32_t *buffer, uint32_t *fifo);
void playback_timing(uint32_t *gap_ms, const char **region, uint32_t *decode_percent,
                     uint32_t *rate, uint32_t *bits);
void playback_shutdown(void);
