#pragma once

#include <stdint.h>

extern const uint16_t MP3_HUFFMAN[];
extern const uint16_t MP3_HUFFMAN_START[34];
extern const uint8_t MP3_LINBITS[32];
extern const uint16_t MP3_LONG_BANDS[9][23];
extern const uint8_t MP3_SHORT_BANDS[9][14];
extern const uint32_t MP3_POW43[1024];
extern const int32_t MP3_QUARTER[4];
extern const int32_t MP3_SYNTH_WINDOW[512];
extern const int32_t MP3_DCT_EVEN[16][16];
extern const int32_t MP3_DCT_ODD[16][16];
extern const int32_t MP3_IMDCT_LONG[18][18];
extern const int32_t MP3_IMDCT_WINDOW[4][36];
extern const int32_t MP3_IMDCT_SHORT[12][6];
extern const int32_t MP3_ALIAS_CS[8];
extern const int32_t MP3_ALIAS_CA[8];
extern const int32_t MP3_INTENSITY[7][2];
