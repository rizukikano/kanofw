#include "png.h"

#include <stddef.h>
#include <string.h>

enum {
    INPUT_BYTES = 1024,
    MAX_SIDE = JPEG_MAX_SIDE,
    MAX_HEIGHT = 16000,
    MAX_BYTES_PER_PIXEL = 4,
    ROW_BYTES = 1 + PNG_MAX_WIDTH * MAX_BYTES_PER_PIXEL,
    PALETTE_ENTRIES = 256,
    MAX_BITS = 15,
    LITERAL_CODES = 288,
    DISTANCE_CODES = 30,
    LENGTH_END = 256,
    CODE_LENGTH_CODES = 19,
    CHUNK_HEADER = 8,
    CRC_BYTES = 4,
    IHDR_BYTES = 13,
    COLOR_GRAY = 0,
    COLOR_RGB = 2,
    COLOR_PALETTE = 3,
    COLOR_GRAY_ALPHA = 4,
    COLOR_RGBA = 6
};

typedef struct Huffman {
    uint16_t count[MAX_BITS + 1];
    uint16_t symbol[LITERAL_CODES];
} Huffman;

typedef struct Decoder {
    const ByteSource *source;
    uint32_t file_position;
    uint32_t end;
    uint32_t chunk_left;
    uint8_t input[INPUT_BYTES];
    uint32_t input_length;
    uint32_t input_position;
    uint32_t bit_buffer;
    int bit_count;
    bool failed;
    bool finished;
    bool aborted;
    bool crc_pending;
    uint8_t *window;
    uint32_t produced;
    uint32_t consumed;
    uint32_t width;
    uint32_t height;
    uint32_t row_length;
    uint32_t bytes_per_pixel;
    uint8_t color_type;
    uint32_t row_index;
    uint32_t crop;
    uint32_t crop_x;
    uint32_t crop_y;
    uint32_t side;
    uint32_t output_row;
    uint32_t row_fraction;
    uint32_t rows_in_output;
    uint32_t column_count_of[MAX_SIDE];
    uint32_t sums[MAX_SIDE][3];
    uint8_t palette[PALETTE_ENTRIES][3];
    uint8_t rows[2][ROW_BYTES];
    int current_row;
    JpegOutput *output;
    Huffman literals;
    Huffman distances;
} Decoder;

static Decoder *decoder_memory;

uint32_t png_memory_needed(void)
{
    return (uint32_t)sizeof(Decoder);
}

void png_set_memory(void *memory, uint32_t bytes)
{
    decoder_memory = bytes >= sizeof(Decoder) ? memory : NULL;
}

static const uint16_t LENGTH_BASE[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,
                                         15, 17, 19, 23, 27, 31, 35, 43, 51,  59,
                                         67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t LENGTH_EXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                         2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t DISTANCE_BASE[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                           33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                           1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t DISTANCE_EXTRA[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                           6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
static const uint8_t CODE_LENGTH_ORDER[CODE_LENGTH_CODES] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                                             11, 4,  12, 3, 13, 2, 14, 1, 15};

static bool read_at(const Decoder *d, uint32_t position, void *buffer, uint32_t length)
{
    return position <= d->end && length <= d->end - position &&
           d->source->read(d->source->context, position, buffer, length);
}

static uint32_t be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

bool png_has_signature(const ByteSource *source, uint32_t offset, uint32_t length)
{
    static const uint8_t SIGNATURE[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    uint8_t bytes[8];
    return length >= 8 && offset <= source->size && length <= source->size - offset &&
           source->read(source->context, offset, bytes, 8) && memcmp(bytes, SIGNATURE, 8) == 0;
}

static bool next_idat(Decoder *d)
{
    for (;;) {
        uint8_t header[CHUNK_HEADER];
        if (!read_at(d, d->file_position, header, CHUNK_HEADER)) {
            return false;
        }
        uint32_t length = be32(header);
        d->file_position += CHUNK_HEADER;
        if (memcmp(header + 4, "IDAT", 4) == 0) {
            d->chunk_left = length;
            return true;
        }
        if (memcmp(header + 4, "IEND", 4) == 0 || length > d->end) {
            return false;
        }
        d->file_position += length + CRC_BYTES;
    }
}

static bool refill(Decoder *d)
{
    while (d->chunk_left == 0) {
        if (d->crc_pending) {
            d->file_position += CRC_BYTES;
            d->crc_pending = false;
        }
        if (!next_idat(d)) {
            return false;
        }
        d->crc_pending = true;
    }
    uint32_t take = d->chunk_left < INPUT_BYTES ? d->chunk_left : INPUT_BYTES;
    if (!read_at(d, d->file_position, d->input, take)) {
        return false;
    }
    d->file_position += take;
    d->chunk_left -= take;
    d->input_length = take;
    d->input_position = 0;
    return true;
}

static uint8_t next_byte(Decoder *d)
{
    if (d->failed) {
        return 0;
    }
    if (d->input_position >= d->input_length && !refill(d)) {
        d->failed = true;
        return 0;
    }
    return d->input[d->input_position++];
}

static uint32_t bits(Decoder *d, int count)
{
    while (d->bit_count < count) {
        d->bit_buffer |= (uint32_t)next_byte(d) << d->bit_count;
        d->bit_count += 8;
    }
    uint32_t value = d->bit_buffer & ((1u << count) - 1);
    d->bit_buffer >>= count;
    d->bit_count -= count;
    return value;
}

static int build(Huffman *h, const uint8_t *lengths, int count)
{
    uint16_t offsets[MAX_BITS + 1];
    memset(h->count, 0, sizeof h->count);
    for (int index = 0; index < count; index++) {
        h->count[lengths[index]]++;
    }
    if (h->count[0] == count) {
        return 0;
    }
    int left = 1;
    for (int length = 1; length <= MAX_BITS; length++) {
        left = (left << 1) - h->count[length];
        if (left < 0) {
            return left;
        }
    }
    offsets[1] = 0;
    for (int length = 1; length < MAX_BITS; length++) {
        offsets[length + 1] = (uint16_t)(offsets[length] + h->count[length]);
    }
    for (int index = 0; index < count; index++) {
        if (lengths[index] != 0) {
            h->symbol[offsets[lengths[index]]++] = (uint16_t)index;
        }
    }
    return left;
}

static int decode_symbol(Decoder *d, const Huffman *h)
{
    int code = 0;
    int first = 0;
    int index = 0;
    for (int length = 1; length <= MAX_BITS; length++) {
        code |= (int)bits(d, 1);
        int count = h->count[length];
        if (code - count < first) {
            return h->symbol[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static uint8_t paeth(uint8_t left, uint8_t above, uint8_t upper_left)
{
    int estimate = left + above - upper_left;
    int to_left = estimate > left ? estimate - left : left - estimate;
    int to_above = estimate > above ? estimate - above : above - estimate;
    int to_upper_left = estimate > upper_left ? estimate - upper_left : upper_left - estimate;
    if (to_left <= to_above && to_left <= to_upper_left) {
        return left;
    }
    return to_above <= to_upper_left ? above : upper_left;
}

static bool unfilter(Decoder *d, uint8_t *row, const uint8_t *above)
{
    uint8_t type = row[0];
    uint8_t *data = row + 1;
    const uint8_t *up = above + 1;
    uint32_t step = d->bytes_per_pixel;
    uint32_t length = d->row_length - 1;
    if (type > 4) {
        return false;
    }
    for (uint32_t index = 0; index < length; index++) {
        uint8_t left = index >= step ? data[index - step] : 0;
        uint8_t upper_left = index >= step ? up[index - step] : 0;
        uint8_t predicted = type == 0   ? 0
                            : type == 1 ? left
                            : type == 2 ? up[index]
                            : type == 3 ? (uint8_t)((left + up[index]) / 2)
                                        : paeth(left, up[index], upper_left);
        data[index] = (uint8_t)(data[index] + predicted);
    }
    return true;
}

static void flush_output_row(Decoder *d)
{
    JpegOutput *output = d->output;
    uint32_t rows = d->rows_in_output;
    for (uint32_t column = 0; column < d->side; column++) {
        uint32_t divisor = d->column_count_of[column] * rows;
        uint32_t red = d->sums[column][0] / divisor;
        uint32_t green = d->sums[column][1] / divisor;
        uint32_t blue = d->sums[column][2] / divisor;
        output->pixels[d->output_row * d->side + column] =
            (uint16_t)((red & 0xF8) << 8 | (green & 0xFC) << 3 | blue >> 3);
        d->sums[column][0] = d->sums[column][1] = d->sums[column][2] = 0;
    }
    d->rows_in_output = 0;
    d->output_row++;
}

static void accumulate_row(Decoder *d, const uint8_t *data)
{
    uint32_t column = 0;
    uint32_t fraction = 0;
    uint32_t step = d->bytes_per_pixel;
    const uint8_t *pixel = data + d->crop_x * step;
    for (uint32_t index = 0; index < d->crop; index++, pixel += step) {
        uint32_t *sum = d->sums[column];
        if (d->color_type == COLOR_PALETTE) {
            const uint8_t *entry = d->palette[pixel[0]];
            sum[0] += entry[0];
            sum[1] += entry[1];
            sum[2] += entry[2];
        } else if (d->color_type == COLOR_GRAY || d->color_type == COLOR_GRAY_ALPHA) {
            sum[0] += pixel[0];
            sum[1] += pixel[0];
            sum[2] += pixel[0];
        } else {
            sum[0] += pixel[0];
            sum[1] += pixel[1];
            sum[2] += pixel[2];
        }
        fraction += d->side;
        if (fraction >= d->crop) {
            fraction -= d->crop;
            column++;
        }
    }
}

static bool process_row(Decoder *d)
{
    uint8_t *row = d->rows[d->current_row];
    const uint8_t *above = d->rows[1 - d->current_row];
    if (!unfilter(d, row, above)) {
        return false;
    }
    uint32_t y = d->row_index++;
    if (y >= d->crop_y && y < d->crop_y + d->crop) {
        accumulate_row(d, row + 1);
        d->rows_in_output++;
        d->row_fraction += d->side;
        if (d->row_fraction >= d->crop) {
            d->row_fraction -= d->crop;
            flush_output_row(d);
            if (d->output->keep_going != NULL && !d->output->keep_going(d->output->context)) {
                d->aborted = true;
                d->failed = true;
                return true;
            }
        }
    }
    d->current_row = 1 - d->current_row;
    if (d->row_index >= d->crop_y + d->crop) {
        d->finished = true;
    }
    return true;
}

static bool drain_rows(Decoder *d)
{
    while (!d->finished && !d->failed && d->produced - d->consumed >= d->row_length) {
        uint8_t *row = d->rows[d->current_row];
        for (uint32_t index = 0; index < d->row_length; index++) {
            row[index] = d->window[(d->consumed + index) & (PNG_WINDOW_BYTES - 1)];
        }
        d->consumed += d->row_length;
        if (!process_row(d)) {
            return false;
        }
    }
    return true;
}

static void put(Decoder *d, uint8_t byte)
{
    d->window[d->produced & (PNG_WINDOW_BYTES - 1)] = byte;
    d->produced++;
}

static bool copy_match(Decoder *d, uint32_t length, uint32_t distance)
{
    if (distance > d->produced) {
        return false;
    }
    for (uint32_t index = 0; index < length; index++) {
        put(d, d->window[(d->produced - distance) & (PNG_WINDOW_BYTES - 1)]);
    }
    return true;
}

static bool stored_block(Decoder *d)
{
    d->bit_buffer = 0;
    d->bit_count = 0;
    uint32_t length = next_byte(d);
    length |= (uint32_t)next_byte(d) << 8;
    uint32_t inverse = next_byte(d);
    inverse |= (uint32_t)next_byte(d) << 8;
    if (d->failed || (length ^ 0xFFFFu) != inverse) {
        return false;
    }
    while (length > 0 && !d->failed && !d->finished) {
        put(d, next_byte(d));
        length--;
        if (d->produced - d->consumed >= d->row_length && !drain_rows(d)) {
            return false;
        }
    }
    return !d->failed || d->finished;
}

static bool codes_block(Decoder *d)
{
    for (;;) {
        int symbol = decode_symbol(d, &d->literals);
        if (symbol < 0 || d->failed) {
            return d->finished;
        }
        if (symbol < LENGTH_END) {
            put(d, (uint8_t)symbol);
        } else if (symbol == LENGTH_END) {
            return true;
        } else {
            symbol -= LENGTH_END + 1;
            if (symbol >= 29) {
                return false;
            }
            uint32_t length = LENGTH_BASE[symbol] + bits(d, LENGTH_EXTRA[symbol]);
            int distance_symbol = decode_symbol(d, &d->distances);
            if (distance_symbol < 0 || distance_symbol >= DISTANCE_CODES) {
                return false;
            }
            uint32_t distance = DISTANCE_BASE[distance_symbol] + bits(d, DISTANCE_EXTRA[distance_symbol]);
            if (!copy_match(d, length, distance)) {
                return false;
            }
        }
        if (d->produced - d->consumed >= d->row_length && !drain_rows(d)) {
            return false;
        }
        if (d->finished) {
            return true;
        }
    }
}

static bool fixed_block(Decoder *d)
{
    uint8_t lengths[LITERAL_CODES];
    int index = 0;
    for (; index < 144; index++) {
        lengths[index] = 8;
    }
    for (; index < 256; index++) {
        lengths[index] = 9;
    }
    for (; index < 280; index++) {
        lengths[index] = 7;
    }
    for (; index < LITERAL_CODES; index++) {
        lengths[index] = 8;
    }
    build(&d->literals, lengths, LITERAL_CODES);
    memset(lengths, 5, DISTANCE_CODES);
    build(&d->distances, lengths, DISTANCE_CODES);
    return codes_block(d);
}

static bool dynamic_block(Decoder *d)
{
    uint8_t lengths[LITERAL_CODES + DISTANCE_CODES];
    int literal_count = (int)bits(d, 5) + 257;
    int distance_count = (int)bits(d, 5) + 1;
    int code_length_count = (int)bits(d, 4) + 4;
    if (literal_count > 286 || distance_count > DISTANCE_CODES) {
        return false;
    }
    for (int index = 0; index < CODE_LENGTH_CODES; index++) {
        lengths[CODE_LENGTH_ORDER[index]] = index < code_length_count ? (uint8_t)bits(d, 3) : 0;
    }
    if (build(&d->distances, lengths, CODE_LENGTH_CODES) != 0) {
        return false;
    }
    int index = 0;
    while (index < literal_count + distance_count) {
        int symbol = decode_symbol(d, &d->distances);
        if (symbol < 0 || d->failed) {
            return false;
        }
        if (symbol < 16) {
            lengths[index++] = (uint8_t)symbol;
            continue;
        }
        uint8_t value = 0;
        int repeat;
        if (symbol == 16) {
            if (index == 0) {
                return false;
            }
            value = lengths[index - 1];
            repeat = 3 + (int)bits(d, 2);
        } else if (symbol == 17) {
            repeat = 3 + (int)bits(d, 3);
        } else {
            repeat = 11 + (int)bits(d, 7);
        }
        if (index + repeat > literal_count + distance_count) {
            return false;
        }
        while (repeat-- > 0) {
            lengths[index++] = value;
        }
    }
    if (lengths[LENGTH_END] == 0) {
        return false;
    }
    int literal_left = build(&d->literals, lengths, literal_count);
    if (literal_left < 0 || (literal_left > 0 && literal_count - d->literals.count[0] != 1)) {
        return false;
    }
    int distance_left = build(&d->distances, lengths + literal_count, distance_count);
    if (distance_left < 0 || (distance_left > 0 && distance_count - d->distances.count[0] != 1)) {
        return false;
    }
    return codes_block(d);
}

static JpegResult inflate_image(Decoder *d)
{
    uint8_t cmf = next_byte(d);
    uint8_t flags = next_byte(d);
    if (d->failed || (cmf & 0x0F) != 8 || (cmf >> 4) > 7 || (flags & 0x20) != 0 ||
        ((cmf << 8) | flags) % 31 != 0) {
        return JPEG_CORRUPT;
    }
    bool last = false;
    while (!last && !d->finished) {
        last = bits(d, 1) != 0;
        uint32_t type = bits(d, 2);
        bool ok = type == 0   ? stored_block(d)
                  : type == 1 ? fixed_block(d)
                  : type == 2 ? dynamic_block(d)
                              : false;
        if (d->aborted) {
            return JPEG_ABORTED;
        }
        if (d->finished) {
            return JPEG_OK;
        }
        if (!ok || d->failed) {
            return JPEG_CORRUPT;
        }
    }
    return d->finished ? JPEG_OK : JPEG_CORRUPT;
}

static JpegResult read_header(Decoder *d, uint32_t offset, uint32_t length)
{
    uint8_t header[IHDR_BYTES];
    d->file_position = offset + 8;
    d->end = offset + length;
    bool have_header = false;
    for (;;) {
        uint8_t chunk[CHUNK_HEADER];
        if (!read_at(d, d->file_position, chunk, CHUNK_HEADER)) {
            return JPEG_CORRUPT;
        }
        uint32_t size = be32(chunk);
        uint32_t body = d->file_position + CHUNK_HEADER;
        if (memcmp(chunk + 4, "IHDR", 4) == 0 && size == IHDR_BYTES) {
            if (!read_at(d, body, header, IHDR_BYTES)) {
                return JPEG_CORRUPT;
            }
            have_header = true;
        } else if (memcmp(chunk + 4, "PLTE", 4) == 0 && size <= sizeof d->palette && size % 3 == 0) {
            if (!read_at(d, body, d->palette, size)) {
                return JPEG_CORRUPT;
            }
        } else if (memcmp(chunk + 4, "IDAT", 4) == 0) {
            break;
        } else if (memcmp(chunk + 4, "IEND", 4) == 0 || size > d->end) {
            return JPEG_CORRUPT;
        }
        d->file_position = body + size + CRC_BYTES;
    }
    if (!have_header) {
        return JPEG_CORRUPT;
    }
    d->width = be32(header);
    d->height = be32(header + 4);
    uint8_t depth = header[8];
    d->color_type = header[9];
    if (d->width == 0 || d->height == 0 || d->width > PNG_MAX_WIDTH || d->height > MAX_HEIGHT ||
        header[10] != 0 || header[11] != 0) {
        return JPEG_CORRUPT;
    }
    if (depth != 8 || header[12] != 0) {
        return JPEG_UNSUPPORTED;
    }
    switch (d->color_type) {
    case COLOR_GRAY:
    case COLOR_PALETTE:
        d->bytes_per_pixel = 1;
        break;
    case COLOR_GRAY_ALPHA:
        d->bytes_per_pixel = 2;
        break;
    case COLOR_RGB:
        d->bytes_per_pixel = 3;
        break;
    case COLOR_RGBA:
        d->bytes_per_pixel = 4;
        break;
    default:
        return JPEG_UNSUPPORTED;
    }
    d->row_length = 1 + d->width * d->bytes_per_pixel;
    return JPEG_OK;
}

static void plan_output(Decoder *d)
{
    d->crop = d->width < d->height ? d->width : d->height;
    d->crop_x = (d->width - d->crop) / 2;
    d->crop_y = (d->height - d->crop) / 2;
    d->side = d->crop < (uint32_t)d->output->max_side ? d->crop : (uint32_t)d->output->max_side;
    d->output->side = (int)d->side;
    uint32_t column = 0;
    uint32_t fraction = 0;
    memset(d->column_count_of, 0, sizeof d->column_count_of);
    for (uint32_t index = 0; index < d->crop; index++) {
        d->column_count_of[column]++;
        fraction += d->side;
        if (fraction >= d->crop) {
            fraction -= d->crop;
            column++;
        }
    }
}

JpegResult png_decode_square(const ByteSource *source, uint32_t offset, uint32_t length,
                             JpegOutput *output, uint8_t *window, uint32_t window_bytes)
{
    Decoder *d = decoder_memory;
    output->side = 0;
    if (output->max_side < 1 || output->max_side > MAX_SIDE ||
        !png_has_signature(source, offset, length)) {
        return JPEG_CORRUPT;
    }
    if (d == NULL || window == NULL || window_bytes < PNG_WINDOW_BYTES) {
        return JPEG_UNSUPPORTED;
    }
    memset(d, 0, sizeof *d);
    d->source = source;
    d->window = window;
    d->output = output;
    JpegResult result = read_header(d, offset, length);
    if (result != JPEG_OK) {
        return result;
    }
    plan_output(d);
    result = inflate_image(d);
    if (result != JPEG_OK) {
        output->side = 0;
    }
    return result;
}
