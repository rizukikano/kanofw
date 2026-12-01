#pragma once

#include <stdint.h>

extern const uint16_t AAC_HUFFMAN_SYMBOLS[1362];
extern const uint16_t AAC_HUFFMAN_START[12];
extern const uint8_t AAC_HUFFMAN_COUNTS[12][20];
extern const uint16_t AAC_SWB_LONG[7][52];
extern const uint8_t AAC_SWB_SHORT[5][16];
extern const uint8_t AAC_RATE_LONG[12];
extern const uint8_t AAC_RATE_SHORT[12];
extern const uint8_t AAC_NUM_SWB_LONG[12];
extern const uint8_t AAC_NUM_SWB_SHORT[12];
extern const uint8_t AAC_TNS_MAX_BANDS_LONG[12];
extern const uint8_t AAC_TNS_MAX_BANDS_SHORT[12];
extern const uint32_t AAC_SAMPLE_RATES[12];
extern const int32_t AAC_TNS_COEFFICIENTS[2][16];
extern const uint32_t AAC_POW43[1025];
extern const int32_t AAC_QUARTER[4];
extern const int32_t AAC_SINE_LONG[1024];
extern const int32_t AAC_KBD_LONG[1024];
extern const int32_t AAC_SINE_SHORT[128];
extern const int32_t AAC_KBD_SHORT[128];
extern const int32_t AAC_TWIDDLE_LONG[1024];
extern const int32_t AAC_TWIDDLE_SHORT[128];
extern const int32_t AAC_FFT_TWIDDLE[512];
