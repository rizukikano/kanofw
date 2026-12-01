#include "jpeg.h"

#include <stddef.h>
#include <string.h>

enum {
    INPUT_BYTES = 2048,
    MAX_SIDE = 160,
    MAX_COMPONENTS = 3,
    BLOCK = 64,
    COEFFICIENT_LIMIT = 2047,
    MARKER_SOI = 0xD8,
    MARKER_EOI = 0xD9,
    MARKER_SOS = 0xDA,
    MARKER_DQT = 0xDB,
    MARKER_DRI = 0xDD,
    MARKER_DHT = 0xC4,
    MARKER_SOF0 = 0xC0,
    MARKER_SOF1 = 0xC1,
    MARKER_SOF2 = 0xC2,
    MAX_DC_SHIFT = 13,
    MARKER_APP14 = 0xEE,
    MARKER_RST0 = 0xD0,
    MARKER_RST7 = 0xD7
};

typedef struct Huffman {
    uint8_t fast_length[256];
    uint8_t fast_symbol[256];
    int32_t max_code[17];
    int32_t value_offset[17];
    uint8_t symbols[256];
    bool defined;
} Huffman;

typedef struct Component {
    uint8_t id;
    uint8_t h;
    uint8_t v;
    uint8_t quant;
    uint8_t dc_table;
    uint8_t ac_table;
    int32_t dc;
} Component;

typedef struct Decoder {
    const ByteSource *source;
    uint32_t position;
    uint32_t end;
    uint8_t input[INPUT_BYTES];
    uint32_t input_length;
    uint32_t input_position;
    bool failed;
    uint32_t bits;
    int bit_count;
    uint8_t marker;
    uint16_t quant[4][BLOCK];
    bool quant_defined[4];
    Huffman dc[2];
    Huffman ac[2];
    Component components[MAX_COMPONENTS];
    int component_count;
    int width;
    int height;
    int restart_interval;
    bool rgb;
    bool progressive;
    int dc_shift;
    int scale;
    int block_size;
    int crop;
    int crop_x;
    int crop_y;
    uint16_t column_source[MAX_SIDE];
    uint16_t row_source[MAX_SIDE];
    uint8_t luma[256];
    uint8_t chroma[2][64];
} Decoder;

static const uint8_t ZIGZAG[BLOCK] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

static Decoder decoder;

static bool refill(Decoder *d)
{
    uint32_t left = d->end - d->position;
    uint32_t take = left < INPUT_BYTES ? left : INPUT_BYTES;
    d->input_position = 0;
    d->input_length = 0;
    if (take == 0 || !d->source->read(d->source->context, d->position, d->input, take)) {
        d->failed = true;
        return false;
    }
    d->position += take;
    d->input_length = take;
    return true;
}

static uint8_t next_byte(Decoder *d)
{
    if (d->input_position >= d->input_length && !refill(d)) {
        return 0;
    }
    return d->input[d->input_position++];
}

static uint32_t next_u16(Decoder *d)
{
    uint32_t high = next_byte(d);
    return high << 8 | next_byte(d);
}

static void skip_bytes(Decoder *d, uint32_t count)
{
    uint32_t buffered = d->input_length - d->input_position;
    if (count <= buffered) {
        d->input_position += count;
        return;
    }
    count -= buffered;
    d->input_position = d->input_length;
    if (count > d->end - d->position) {
        d->failed = true;
        d->position = d->end;
        return;
    }
    d->position += count;
}

static uint8_t scan_byte(Decoder *d)
{
    if (d->marker != 0 || d->failed) {
        return 0;
    }
    uint8_t byte = next_byte(d);
    if (byte != 0xFF) {
        return byte;
    }
    uint8_t following = next_byte(d);
    while (following == 0xFF) {
        following = next_byte(d);
    }
    if (following == 0) {
        return 0xFF;
    }
    d->marker = following;
    return 0;
}

static void fill_bits(Decoder *d)
{
    while (d->bit_count <= 24) {
        d->bits |= (uint32_t)scan_byte(d) << (24 - d->bit_count);
        d->bit_count += 8;
    }
}

static uint32_t peek_bits(Decoder *d, int count)
{
    if (d->bit_count < count) {
        fill_bits(d);
    }
    return d->bits >> (32 - count);
}

static void drop_bits(Decoder *d, int count)
{
    d->bits <<= count;
    d->bit_count -= count;
}

static int32_t receive_extend(Decoder *d, int count)
{
    if (count == 0) {
        return 0;
    }
    int32_t value = (int32_t)peek_bits(d, count);
    drop_bits(d, count);
    return value < (1 << (count - 1)) ? value - (1 << count) + 1 : value;
}

static bool build_huffman(Huffman *table, const uint8_t counts[17])
{
    int32_t code = 0;
    int32_t index = 0;
    memset(table->fast_length, 0, sizeof table->fast_length);
    for (int length = 1; length <= 16; length++) {
        table->value_offset[length] = index - code;
        for (int item = 0; item < counts[length]; item++, code++, index++) {
            if (code >= 1 << length) {
                return false;
            }
            if (length <= 8) {
                int first = code << (8 - length);
                for (int fill = 0; fill < 1 << (8 - length); fill++) {
                    table->fast_length[first + fill] = (uint8_t)length;
                    table->fast_symbol[first + fill] = table->symbols[index];
                }
            }
        }
        table->max_code[length] = counts[length] != 0 ? code - 1 : -1;
        code <<= 1;
    }
    table->defined = true;
    return true;
}

static int decode_symbol(Decoder *d, const Huffman *table)
{
    uint32_t window = peek_bits(d, 16);
    uint8_t length = table->fast_length[window >> 8];
    if (length != 0) {
        drop_bits(d, length);
        return table->fast_symbol[window >> 8];
    }
    for (int bits = 9; bits <= 16; bits++) {
        int32_t code = (int32_t)(window >> (16 - bits));
        if (code <= table->max_code[bits]) {
            drop_bits(d, bits);
            return table->symbols[(code + table->value_offset[bits]) & 0xFF];
        }
    }
    d->failed = true;
    return 0;
}

static bool read_quant_tables(Decoder *d, uint32_t length)
{
    while (length >= 65) {
        uint8_t info = next_byte(d);
        bool wide = info >> 4 != 0;
        if ((info & 0xF) > 3 || (wide && length < 129)) {
            return false;
        }
        uint16_t *table = d->quant[info & 0xF];
        for (int index = 0; index < BLOCK; index++) {
            table[index] = (uint16_t)(wide ? next_u16(d) : next_byte(d));
        }
        d->quant_defined[info & 0xF] = true;
        length -= wide ? 129 : 65;
    }
    return length == 0;
}

static bool read_huffman_tables(Decoder *d, uint32_t length)
{
    while (length >= 17) {
        uint8_t info = next_byte(d);
        uint8_t counts[17] = {0};
        uint32_t total = 0;
        for (int index = 1; index <= 16; index++) {
            counts[index] = next_byte(d);
            total += counts[index];
        }
        if ((info & 0xF) > 1 || info >> 4 > 1 || total > 256 || total > length - 17) {
            return false;
        }
        Huffman *table = info >> 4 == 0 ? &d->dc[info & 0xF] : &d->ac[info & 0xF];
        for (uint32_t index = 0; index < total; index++) {
            table->symbols[index] = next_byte(d);
        }
        if (!build_huffman(table, counts)) {
            return false;
        }
        length -= 17 + total;
    }
    return length == 0;
}

static JpegResult read_frame(Decoder *d, uint32_t length)
{
    if (length < 6 || next_byte(d) != 8) {
        return JPEG_UNSUPPORTED;
    }
    d->height = (int)next_u16(d);
    d->width = (int)next_u16(d);
    d->component_count = next_byte(d);
    if (d->width == 0 || d->height == 0) {
        return JPEG_CORRUPT;
    }
    if ((d->component_count != 1 && d->component_count != 3) ||
        length != 6 + 3u * (uint32_t)d->component_count) {
        return JPEG_UNSUPPORTED;
    }
    for (int index = 0; index < d->component_count; index++) {
        Component *component = &d->components[index];
        component->id = next_byte(d);
        uint8_t sampling = next_byte(d);
        component->h = sampling >> 4;
        component->v = sampling & 0xF;
        component->quant = next_byte(d);
        bool luma_ok = component->h >= 1 && component->h <= 2 && component->v >= 1 &&
                       component->v <= 2;
        bool chroma_ok = component->h == 1 && component->v == 1;
        if (component->quant > 3 || !(index == 0 ? luma_ok : chroma_ok)) {
            return JPEG_UNSUPPORTED;
        }
    }
    if (d->component_count == 1) {
        d->components[0].h = 1;
        d->components[0].v = 1;
    }
    return JPEG_OK;
}

static JpegResult read_scan_header(Decoder *d, uint32_t length)
{
    int count = next_byte(d);
    if (d->component_count == 0 || count != d->component_count ||
        length != 4 + 2u * (uint32_t)count) {
        return d->component_count == 0 ? JPEG_CORRUPT : JPEG_UNSUPPORTED;
    }
    for (int index = 0; index < count; index++) {
        Component *component = &d->components[index];
        uint8_t id = next_byte(d);
        uint8_t tables = next_byte(d);
        component->dc_table = tables >> 4;
        component->ac_table = tables & 0xF;
        bool ac_missing = !d->progressive && !d->ac[component->ac_table].defined;
        if (id != component->id || component->dc_table > 1 || component->ac_table > 1 ||
            !d->dc[component->dc_table].defined || ac_missing ||
            !d->quant_defined[component->quant]) {
            return JPEG_CORRUPT;
        }
    }
    uint8_t first = next_byte(d);
    uint8_t last = next_byte(d);
    uint8_t approximation = next_byte(d);
    if (!d->progressive) {
        return JPEG_OK;
    }
    d->dc_shift = approximation & 0xF;
    bool first_dc_scan = first == 0 && last == 0 && approximation >> 4 == 0;
    return first_dc_scan && d->dc_shift <= MAX_DC_SHIFT ? JPEG_OK : JPEG_UNSUPPORTED;
}

static int32_t clamp_coefficient(int32_t value)
{
    return value < -COEFFICIENT_LIMIT ? -COEFFICIENT_LIMIT
           : value > COEFFICIENT_LIMIT ? COEFFICIENT_LIMIT
                                       : value;
}

static bool decode_block(Decoder *d, Component *component, int32_t coefficients[BLOCK])
{
    const uint16_t *quant = d->quant[component->quant];
    const Huffman *ac = &d->ac[component->ac_table];
    bool keep = d->scale != 8;
    if (keep) {
        memset(coefficients, 0, BLOCK * sizeof coefficients[0]);
    }
    int size = decode_symbol(d, &d->dc[component->dc_table]);
    if (size > 11) {
        return false;
    }
    component->dc += receive_extend(d, size);
    component->dc = component->dc < -32768 ? -32768 : component->dc > 32767 ? 32767 : component->dc;
    int64_t scaled = (int64_t)component->dc * (1 << d->dc_shift) * quant[0];
    scaled = scaled > INT32_MAX ? INT32_MAX : scaled < -INT32_MAX ? -INT32_MAX : scaled;
    coefficients[0] = clamp_coefficient((int32_t)scaled);
    if (d->progressive) {
        return !d->failed;
    }
    for (int index = 1; index < BLOCK;) {
        int symbol = decode_symbol(d, ac);
        int run = symbol >> 4;
        int bits = symbol & 0xF;
        if (bits == 0) {
            if (run != 15) {
                break;
            }
            index += 16;
            continue;
        }
        index += run;
        if (index >= BLOCK) {
            return false;
        }
        int32_t value = receive_extend(d, bits);
        if (keep) {
            coefficients[ZIGZAG[index]] = clamp_coefficient(value * quant[index]);
        }
        index++;
    }
    return !d->failed;
}

static void inverse_dct_line(const int32_t *in, int stride, int32_t *out, int out_stride,
                             int shift)
{
    enum { C1 = 4017, C2 = 3784, C3 = 3406, C4 = 2896, C5 = 2276, C6 = 1567, C7 = 799 };
    int32_t x0 = in[0], x1 = in[stride], x2 = in[2 * stride], x3 = in[3 * stride];
    int32_t x4 = in[4 * stride], x5 = in[5 * stride], x6 = in[6 * stride], x7 = in[7 * stride];
    int32_t e0 = (x0 + x4) * C4;
    int32_t e1 = (x0 - x4) * C4;
    int32_t e2 = x2 * C6 - x6 * C2;
    int32_t e3 = x2 * C2 + x6 * C6;
    int32_t even[4] = {e0 + e3, e1 + e2, e1 - e2, e0 - e3};
    int32_t odd[4] = {x1 * C1 + x3 * C3 + x5 * C5 + x7 * C7, x1 * C3 - x3 * C7 - x5 * C1 - x7 * C5,
                      x1 * C5 - x3 * C1 + x5 * C7 + x7 * C3, x1 * C7 - x3 * C5 + x5 * C3 - x7 * C1};
    int32_t round = 1 << (shift - 1);
    for (int index = 0; index < 4; index++) {
        out[index * out_stride] = (even[index] + odd[index] + round) >> shift;
        out[(7 - index) * out_stride] = (even[index] - odd[index] + round) >> shift;
    }
}

static uint8_t clamp_pixel(int32_t value)
{
    return value < 0 ? 0 : value > 255 ? 255 : (uint8_t)value;
}

static void block_to_pixels(const Decoder *d, const int32_t coefficients[BLOCK], uint8_t *out,
                            int stride)
{
    if (d->scale == 8) {
        out[0] = clamp_pixel(((coefficients[0] + 4) >> 3) + 128);
        return;
    }
    int32_t rows[BLOCK];
    int32_t pixels[BLOCK];
    for (int column = 0; column < 8; column++) {
        inverse_dct_line(coefficients + column, 8, rows + column, 8, 10);
    }
    for (int row = 0; row < 8; row++) {
        inverse_dct_line(rows + row * 8, 1, pixels + row * 8, 1, 16);
    }
    int scale = d->scale;
    for (int y = 0; y < d->block_size; y++) {
        for (int x = 0; x < d->block_size; x++) {
            int32_t sum = 0;
            for (int inner = 0; inner < scale * scale; inner++) {
                sum += pixels[(y * scale + inner / scale) * 8 + x * scale + inner % scale];
            }
            out[y * stride + x] = clamp_pixel((sum + scale * scale / 2) / (scale * scale) + 128);
        }
    }
}

static bool decode_mcu(Decoder *d)
{
    int32_t coefficients[BLOCK];
    Component *luma = &d->components[0];
    int luma_stride = d->block_size * luma->h;
    for (int block_y = 0; block_y < luma->v; block_y++) {
        for (int block_x = 0; block_x < luma->h; block_x++) {
            if (!decode_block(d, luma, coefficients)) {
                return false;
            }
            block_to_pixels(d, coefficients,
                            d->luma + block_y * d->block_size * luma_stride +
                                block_x * d->block_size,
                            luma_stride);
        }
    }
    for (int index = 1; index < d->component_count; index++) {
        if (!decode_block(d, &d->components[index], coefficients)) {
            return false;
        }
        block_to_pixels(d, coefficients, d->chroma[index - 1], d->block_size);
    }
    return true;
}

static uint16_t pack_pixel(int32_t red, int32_t green, int32_t blue)
{
    return (uint16_t)((clamp_pixel(red) >> 3) << 11 | (clamp_pixel(green) >> 2) << 5 |
                      clamp_pixel(blue) >> 3);
}

static uint16_t mcu_pixel(const Decoder *d, int x, int y)
{
    const Component *luma = &d->components[0];
    int32_t first = d->luma[y * d->block_size * luma->h + x];
    if (d->component_count == 1) {
        return pack_pixel(first, first, first);
    }
    int chroma_index = (y / luma->v) * d->block_size + x / luma->h;
    int32_t second = d->chroma[0][chroma_index];
    int32_t third = d->chroma[1][chroma_index];
    if (d->rgb) {
        return pack_pixel(first, second, third);
    }
    int32_t cb = second - 128;
    int32_t cr = third - 128;
    return pack_pixel(first + ((91881 * cr + 32768) >> 16),
                      first - ((22554 * cb + 46802 * cr + 32768) >> 16),
                      first + ((116130 * cb + 32768) >> 16));
}

static int first_at_least(const uint16_t *sources, int count, int start, int value)
{
    while (start < count && sources[start] < value) {
        start++;
    }
    return start;
}

static void emit_mcu(const Decoder *d, const JpegOutput *output, int left, int top, int first_row,
                     int first_column)
{
    int width = d->block_size * d->components[0].h;
    int height = d->block_size * d->components[0].v;
    for (int row = first_row; row < output->side && d->row_source[row] < top + height; row++) {
        for (int column = first_column;
             column < output->side && d->column_source[column] < left + width; column++) {
            output->pixels[row * output->side + column] =
                mcu_pixel(d, d->column_source[column] - left, d->row_source[row] - top);
        }
    }
}

static bool restart(Decoder *d, int expected)
{
    d->bits = 0;
    d->bit_count = 0;
    while (d->marker == 0 && !d->failed) {
        if (next_byte(d) == 0xFF) {
            uint8_t following = next_byte(d);
            d->marker = following != 0 && following != 0xFF ? following : 0;
        }
    }
    if (d->marker != MARKER_RST0 + (expected & 7)) {
        return false;
    }
    d->marker = 0;
    for (int index = 0; index < d->component_count; index++) {
        d->components[index].dc = 0;
    }
    return true;
}

static JpegResult decode_scan(Decoder *d, JpegOutput *output)
{
    int mcu_width = d->block_size * d->components[0].h;
    int mcu_height = d->block_size * d->components[0].v;
    int columns = (d->width + 8 * d->components[0].h - 1) / (8 * d->components[0].h);
    int rows = (d->height + 8 * d->components[0].v - 1) / (8 * d->components[0].v);
    int row_cursor = 0;
    int done = 0;
    for (int mcu_y = 0; mcu_y < rows && row_cursor < output->side; mcu_y++) {
        if (output->keep_going != NULL && !output->keep_going(output->context)) {
            return JPEG_ABORTED;
        }
        int top = mcu_y * mcu_height;
        int column_cursor = 0;
        for (int mcu_x = 0; mcu_x < columns; mcu_x++, done++) {
            if (d->restart_interval != 0 && done != 0 && done % d->restart_interval == 0 &&
                !restart(d, done / d->restart_interval - 1)) {
                return JPEG_CORRUPT;
            }
            if (!decode_mcu(d)) {
                return JPEG_CORRUPT;
            }
            int left = mcu_x * mcu_width;
            column_cursor = first_at_least(d->column_source, output->side, column_cursor, left);
            emit_mcu(d, output, left, top, row_cursor, column_cursor);
        }
        row_cursor = first_at_least(d->row_source, output->side, row_cursor, top + mcu_height);
    }
    return JPEG_OK;
}

static void plan_output(Decoder *d, JpegOutput *output)
{
    int shortest = d->width < d->height ? d->width : d->height;
    d->scale = 8;
    while (!d->progressive && d->scale > 1 && shortest / d->scale < output->max_side) {
        d->scale /= 2;
    }
    d->block_size = 8 / d->scale;
    int scaled_width = (d->width + d->scale - 1) / d->scale;
    int scaled_height = (d->height + d->scale - 1) / d->scale;
    d->crop = scaled_width < scaled_height ? scaled_width : scaled_height;
    d->crop_x = (scaled_width - d->crop) / 2;
    d->crop_y = (scaled_height - d->crop) / 2;
    output->side = d->crop < output->max_side ? d->crop : output->max_side;
    for (int index = 0; index < output->side; index++) {
        int offset = (int)(((int64_t)index * d->crop + d->crop / 2) / output->side);
        d->column_source[index] = (uint16_t)(d->crop_x + offset);
        d->row_source[index] = (uint16_t)(d->crop_y + offset);
    }
}

static JpegResult read_segment(Decoder *d, uint8_t marker, JpegOutput *output, bool *finished)
{
    uint32_t length = next_u16(d);
    if (length < 2 || d->failed) {
        return JPEG_CORRUPT;
    }
    length -= 2;
    if (marker == MARKER_DQT) {
        return read_quant_tables(d, length) ? JPEG_OK : JPEG_CORRUPT;
    }
    if (marker == MARKER_DHT) {
        return read_huffman_tables(d, length) ? JPEG_OK : JPEG_CORRUPT;
    }
    if (marker == MARKER_SOF0 || marker == MARKER_SOF1 || marker == MARKER_SOF2) {
        d->progressive = marker == MARKER_SOF2;
        return d->component_count != 0 ? JPEG_CORRUPT : read_frame(d, length);
    }
    if (marker >= 0xC2 && marker <= 0xCF && marker != 0xC8 && marker != 0xCC) {
        return JPEG_UNSUPPORTED;
    }
    if (marker == MARKER_DRI && length == 2) {
        d->restart_interval = (int)next_u16(d);
        return JPEG_OK;
    }
    if (marker == MARKER_APP14 && length >= 12) {
        uint8_t adobe[12];
        for (int index = 0; index < 12; index++) {
            adobe[index] = next_byte(d);
        }
        d->rgb = memcmp(adobe, "Adobe", 5) == 0 && adobe[11] == 0;
        skip_bytes(d, length - 12);
        return JPEG_OK;
    }
    if (marker == MARKER_SOS) {
        JpegResult result = read_scan_header(d, length);
        if (result != JPEG_OK) {
            return result;
        }
        plan_output(d, output);
        *finished = true;
        return decode_scan(d, output);
    }
    skip_bytes(d, length);
    return JPEG_OK;
}

JpegResult jpeg_decode_square(const ByteSource *source, uint32_t offset, uint32_t length,
                              JpegOutput *output)
{
    Decoder *d = &decoder;
    memset(d, 0, sizeof *d);
    output->side = 0;
    if (output->max_side < 1 || output->max_side > MAX_SIDE || offset > source->size ||
        length > source->size - offset) {
        return JPEG_CORRUPT;
    }
    d->source = source;
    d->position = offset;
    d->end = offset + length;
    if (next_byte(d) != 0xFF || next_byte(d) != MARKER_SOI) {
        return JPEG_UNSUPPORTED;
    }
    bool finished = false;
    while (!finished) {
        uint8_t marker = next_byte(d);
        if (marker == 0xFF || d->failed) {
            if (d->failed) {
                return JPEG_CORRUPT;
            }
            continue;
        }
        if (marker == MARKER_EOI || marker == 0) {
            return JPEG_CORRUPT;
        }
        if (marker == MARKER_SOI || (marker >= MARKER_RST0 && marker <= MARKER_RST7)) {
            continue;
        }
        JpegResult result = read_segment(d, marker, output, &finished);
        if (result != JPEG_OK) {
            return result;
        }
    }
    return JPEG_OK;
}
