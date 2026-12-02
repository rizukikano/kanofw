#include "jpeg.h"

#include <stddef.h>
#include <string.h>

#include "jpeg_tables.h"

enum {
    INPUT_BYTES = 2048,
    MAX_SIDE = JPEG_MAX_SIDE,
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
    HALF_SIDE = MAX_SIDE / 2,
    MAX_SHIFT = 13,
    LAST_COEFFICIENT = 63,
    BASIS_SHIFT = 14,
    SUM_SHIFT = 4,
    VALUE_LIMIT = 32767,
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

typedef struct Plane {
    int16_t *wide;
    int8_t *narrow;
    int width;
    int step;
    int span_x;
    int span_y;
    int detail_x;
    int detail_y;
    int blocks_wide;
    int blocks_high;
} Plane;

typedef struct Target {
    int x0;
    int x1;
    int y0;
    int y1;
    int left;
    int top;
} Target;

typedef struct Scan {
    Component *members[MAX_COMPONENTS];
    int count;
    int first;
    int last;
    int high;
    int low;
} Scan;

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
    bool planned;
    uint8_t dc_seen;
    int eob_run;
    Plane planes[MAX_COMPONENTS];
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
static uint8_t *scratch;

uint32_t jpeg_scratch_needed(void)
{
    return JPEG_SCRATCH_BYTES;
}

void jpeg_set_scratch(void *memory, uint32_t bytes)
{
    scratch = bytes >= jpeg_scratch_needed() ? memory : NULL;
}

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
        if (id != component->id || component->dc_table > 1 || component->ac_table > 1 ||
            !d->dc[component->dc_table].defined || !d->ac[component->ac_table].defined ||
            !d->quant_defined[component->quant]) {
            return JPEG_CORRUPT;
        }
    }
    skip_bytes(d, 3);
    return JPEG_OK;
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
    coefficients[0] = clamp_coefficient(component->dc * quant[0]);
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

static uint16_t ycc_pixel(int32_t luma, int32_t cb, int32_t cr)
{
    return pack_pixel(luma + ((91881 * cr + 32768) >> 16),
                      luma - ((22554 * cb + 46802 * cr + 32768) >> 16),
                      luma + ((116130 * cb + 32768) >> 16));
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
    return ycc_pixel(first, second - 128, third - 128);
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

static void find_marker(Decoder *d)
{
    d->bits = 0;
    d->bit_count = 0;
    while (d->marker == 0 && !d->failed) {
        if (next_byte(d) == 0xFF) {
            uint8_t following = next_byte(d);
            d->marker = following != 0 && following != 0xFF ? following : 0;
        }
    }
}

static bool restart(Decoder *d, int expected)
{
    find_marker(d);
    if (d->marker != MARKER_RST0 + (expected & 7)) {
        return false;
    }
    d->marker = 0;
    d->eob_run = 0;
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
    while (d->scale > 1 && shortest / d->scale < output->max_side) {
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

static int first_target(const uint16_t *sources, int count, int step, int value)
{
    int low = 0;
    int high = count;
    while (low < high) {
        int middle = (low + high) / 2;
        if (sources[middle * step] < value) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

static Target locate(const Decoder *d, const Plane *plane, int block_x, int block_y)
{
    Target target = {.left = block_x * plane->span_x, .top = block_y * plane->span_y};
    target.x0 = first_target(d->column_source, plane->width, plane->step, target.left);
    target.x1 = first_target(d->column_source, plane->width, plane->step,
                             target.left + plane->span_x);
    target.y0 = first_target(d->row_source, plane->width, plane->step, target.top);
    target.y1 = first_target(d->row_source, plane->width, plane->step, target.top + plane->span_y);
    return target;
}

static void add_coefficient(const Decoder *d, const Plane *plane, const Target *target,
                            int position, int64_t value)
{
    value = value > VALUE_LIMIT ? VALUE_LIMIT : value < -VALUE_LIMIT ? -VALUE_LIMIT : value;
    const int16_t *across = JPEG_BASIS[position & 7] + plane->detail_x - 1;
    const int16_t *down = JPEG_BASIS[position >> 3] + plane->detail_y - 1;
    for (int y = target->y0; y < target->y1; y++) {
        int inside_y = d->row_source[y * plane->step] - target->top;
        int32_t weight_y = down[inside_y * plane->detail_y / plane->span_y];
        for (int x = target->x0; x < target->x1 && weight_y != 0; x++) {
            int inside_x = d->column_source[x * plane->step] - target->left;
            int32_t weight = weight_y * across[inside_x * plane->detail_x / plane->span_x] /
                             (1 << BASIS_SHIFT);
            int32_t amount = ((int32_t)value * weight) / (1 << (BASIS_SHIFT - SUM_SHIFT));
            int index = y * plane->width + x;
            if (plane->wide != NULL) {
                int32_t sum = plane->wide[index] + amount;
                plane->wide[index] = (int16_t)(sum > INT16_MAX ? INT16_MAX : sum < -INT16_MAX ? -INT16_MAX : sum);
            } else {
                int32_t sum = plane->narrow[index] + amount / (1 << SUM_SHIFT);
                plane->narrow[index] = (int8_t)(sum > INT8_MAX ? INT8_MAX : sum < -INT8_MAX ? -INT8_MAX : sum);
            }
        }
    }
}

static bool progressive_block(Decoder *d, const Scan *scan, Component *component, int block_x,
                              int block_y)
{
    const Plane *plane = &d->planes[component - d->components];
    const uint16_t *quant = d->quant[component->quant];
    Target target = locate(d, plane, block_x, block_y);
    int64_t unit = (int64_t)1 << scan->low;
    if (scan->first == 0) {
        int64_t value;
        if (scan->high == 0) {
            int size = decode_symbol(d, &d->dc[component->dc_table]);
            if (size > 11) {
                return false;
            }
            component->dc += receive_extend(d, size);
            value = (int64_t)component->dc * unit;
        } else {
            value = peek_bits(d, 1) != 0 ? unit : 0;
            drop_bits(d, 1);
        }
        add_coefficient(d, plane, &target, 0, value * quant[0]);
        return !d->failed;
    }
    if (d->eob_run > 0) {
        d->eob_run--;
        return true;
    }
    for (int index = scan->first; index <= scan->last; index++) {
        int symbol = decode_symbol(d, &d->ac[component->ac_table]);
        int run = symbol >> 4;
        int size = symbol & 0xF;
        if (size == 0) {
            if (run == 15) {
                index += 15;
                continue;
            }
            d->eob_run = (1 << run) - 1;
            if (run != 0) {
                d->eob_run += (int)peek_bits(d, run);
                drop_bits(d, run);
            }
            break;
        }
        index += run;
        if (index > scan->last || d->failed) {
            return false;
        }
        int64_t value = receive_extend(d, size) * unit;
        value += value > 0 ? unit / 2 : -(unit / 2);
        add_coefficient(d, plane, &target, ZIGZAG[index], value * quant[index]);
    }
    return !d->failed;
}

static JpegResult progressive_blocks(Decoder *d, const Scan *scan, JpegOutput *output)
{
    const Component *luma = &d->components[0];
    bool interleaved = scan->count > 1;
    const Plane *alone = &d->planes[scan->members[0] - d->components];
    int columns = interleaved ? (d->width + 8 * luma->h - 1) / (8 * luma->h) : alone->blocks_wide;
    int rows = interleaved ? (d->height + 8 * luma->v - 1) / (8 * luma->v) : alone->blocks_high;
    int done = 0;
    for (int row = 0; row < rows; row++) {
        if (output->keep_going != NULL && !output->keep_going(output->context)) {
            return JPEG_ABORTED;
        }
        for (int column = 0; column < columns; column++, done++) {
            if (d->restart_interval != 0 && done != 0 && done % d->restart_interval == 0 &&
                !restart(d, done / d->restart_interval - 1)) {
                d->failed = true;
                return JPEG_OK;
            }
            for (int member = 0; member < scan->count; member++) {
                Component *component = scan->members[member];
                int across = interleaved ? component->h : 1;
                int down = interleaved ? component->v : 1;
                for (int block = 0; block < across * down; block++) {
                    if (!progressive_block(d, scan, component, column * across + block % across,
                                           row * down + block / across)) {
                        d->failed = true;
                        return JPEG_OK;
                    }
                }
            }
        }
    }
    return JPEG_OK;
}

static bool read_progressive_header(Decoder *d, uint32_t length, Scan *scan)
{
    scan->count = next_byte(d);
    if (scan->count < 1 || scan->count > d->component_count ||
        length != 4 + 2u * (uint32_t)scan->count) {
        return false;
    }
    for (int member = 0; member < scan->count; member++) {
        uint8_t id = next_byte(d);
        uint8_t tables = next_byte(d);
        Component *found = NULL;
        for (int index = 0; index < d->component_count; index++) {
            if (d->components[index].id == id) {
                found = &d->components[index];
            }
        }
        if (found == NULL || tables >> 4 > 1 || (tables & 0xF) > 1 ||
            !d->quant_defined[found->quant]) {
            return false;
        }
        found->dc_table = tables >> 4;
        found->ac_table = tables & 0xF;
        scan->members[member] = found;
    }
    scan->first = next_byte(d);
    scan->last = next_byte(d);
    uint8_t approximation = next_byte(d);
    scan->high = approximation >> 4;
    scan->low = approximation & 0xF;
    bool spectrum_ok = scan->first == 0 ? scan->last == 0
                                        : scan->count == 1 && scan->last >= scan->first &&
                                              scan->last <= LAST_COEFFICIENT;
    if (d->failed || !spectrum_ok || scan->low > MAX_SHIFT) {
        return false;
    }
    for (int member = 0; member < scan->count; member++) {
        const Component *component = scan->members[member];
        bool needs_dc = scan->first == 0 && scan->high == 0;
        bool needs_ac = scan->first != 0 && scan->high == 0;
        if ((needs_dc && !d->dc[component->dc_table].defined) ||
            (needs_ac && !d->ac[component->ac_table].defined)) {
            return false;
        }
    }
    return true;
}

static void plan_planes(Decoder *d, JpegOutput *output)
{
    const Component *luma = &d->components[0];
    int half = (output->side + 1) / 2;
    for (int index = 0; index < d->component_count; index++) {
        const Component *component = &d->components[index];
        Plane *plane = &d->planes[index];
        plane->span_x = d->block_size * luma->h / component->h;
        plane->span_y = d->block_size * luma->v / component->v;
        plane->detail_x = plane->span_x < 8 ? plane->span_x : 8;
        plane->detail_y = plane->span_y < 8 ? plane->span_y : 8;
        plane->blocks_wide = ((d->width * component->h + luma->h - 1) / luma->h + 7) / 8;
        plane->blocks_high = ((d->height * component->v + luma->v - 1) / luma->v + 7) / 8;
        plane->step = index == 0 ? 1 : 2;
        plane->width = index == 0 ? output->side : half;
        plane->wide = index == 0 ? (int16_t *)output->pixels : NULL;
        plane->narrow = index == 0 ? NULL
                                   : (int8_t *)scratch + (index - 1) * HALF_SIDE * HALF_SIDE;
    }
    memset(output->pixels, 0, (size_t)output->side * (size_t)output->side * sizeof output->pixels[0]);
    if (d->component_count > 1) {
        memset(scratch, 0, jpeg_scratch_needed());
    }
    d->planned = true;
}

static JpegResult progressive_scan(Decoder *d, uint32_t length, JpegOutput *output, bool *enough)
{
    Scan scan;
    if (!read_progressive_header(d, length, &scan)) {
        return JPEG_CORRUPT;
    }
    if (!d->planned) {
        plan_output(d, output);
        plan_planes(d, output);
    }
    uint8_t every = (uint8_t)((1u << d->component_count) - 1);
    bool refines_detail = scan.first != 0 && scan.high != 0;
    if (scan.first != 0 && d->block_size == 1 && d->dc_seen == every) {
        *enough = true;
        return JPEG_OK;
    }
    if (refines_detail || (scan.first != 0 && d->block_size == 1)) {
        return JPEG_OK;
    }
    d->bits = 0;
    d->bit_count = 0;
    d->marker = 0;
    d->eob_run = 0;
    for (int member = 0; member < scan.count; member++) {
        scan.members[member]->dc = 0;
        if (scan.first == 0) {
            d->dc_seen |= (uint8_t)(1u << (scan.members[member] - d->components));
        }
    }
    return progressive_blocks(d, &scan, output);
}

static void finish_progressive(const Decoder *d, JpegOutput *output)
{
    int side = output->side;
    const Plane *blue = &d->planes[1];
    const Plane *red = &d->planes[2];
    const int16_t *sums = (const int16_t *)output->pixels;
    for (int y = 0; y < side; y++) {
        for (int x = 0; x < side; x++) {
            int index = y * side + x;
            int32_t luma = (sums[index] + (1 << (SUM_SHIFT - 1))) / (1 << SUM_SHIFT) + 128;
            if (d->component_count == 1) {
                output->pixels[index] = pack_pixel(luma, luma, luma);
                continue;
            }
            int chroma = (y / 2) * blue->width + x / 2;
            output->pixels[index] = ycc_pixel(luma, blue->narrow[chroma], red->narrow[chroma]);
        }
    }
}

static uint8_t following_marker(Decoder *d)
{
    uint8_t marker;
    do {
        find_marker(d);
        marker = d->marker;
        d->marker = 0;
    } while (!d->failed && marker >= MARKER_RST0 && marker <= MARKER_RST7);
    return d->failed ? 0 : marker;
}

static JpegResult decode_progressive(Decoder *d, uint32_t length, JpegOutput *output)
{
    if (d->rgb || (d->component_count > 1 && scratch == NULL)) {
        return JPEG_UNSUPPORTED;
    }
    uint8_t marker = MARKER_SOS;
    bool enough = false;
    while (!enough) {
        if (marker == MARKER_SOS) {
            JpegResult result = progressive_scan(d, length, output, &enough);
            if (result != JPEG_OK) {
                return d->dc_seen != 0 && result == JPEG_CORRUPT ? JPEG_OK : result;
            }
        } else if (marker == MARKER_DHT) {
            if (!read_huffman_tables(d, length)) {
                break;
            }
        } else if (marker == MARKER_DRI && length == 2) {
            d->restart_interval = (int)next_u16(d);
        } else {
            skip_bytes(d, length);
        }
        marker = following_marker(d);
        if (marker == 0 || marker == MARKER_EOI) {
            break;
        }
        length = next_u16(d);
        if (length < 2 || d->failed) {
            break;
        }
        length -= 2;
    }
    if (d->dc_seen == 0) {
        return JPEG_CORRUPT;
    }
    finish_progressive(d, output);
    return JPEG_OK;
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
    if (marker == MARKER_SOS && d->progressive) {
        *finished = true;
        return decode_progressive(d, length, output);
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
