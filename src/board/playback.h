#pragma once

#include <stdbool.h>
#include <stdint.h>

uint32_t playback_memory_needed(void);
void playback_set_memory(void *area, uint32_t bytes);
uint32_t playback_ring_bytes(void);
void playback_set_ring(void *area, uint32_t bytes);
void playback_service(void);
void playback_dropouts(uint32_t *buffer, uint32_t *fifo);
void playback_timing(uint32_t *gap_ms, const char **region, uint32_t *decode_percent,
                     uint32_t *rate, uint32_t *bits);
void playback_shutdown(void);
bool playback_stream_open(uint32_t rate, uint8_t bits);
int32_t *playback_stream_left(void);
int32_t *playback_stream_right(void);
uint32_t playback_stream_queued(void);
void playback_stream_write(int frames, int correction, uint32_t lead_frames);
bool playback_settling(void);
