#include "flac.h"

#include <stddef.h>

enum {
    MAX_LPC_ORDER = 32,
    CHANNELS_LEFT_SIDE = 8,
    CHANNELS_SIDE_RIGHT = 9,
    CHANNELS_MID_SIDE = 10,
    SYNC_CODE = 0x3FFE,
    RESYNC_LIMIT = 1 << 20,
    WINDOW_SAMPLES = 256
};

typedef struct Frame {
    int block_size;
    int channel_mode;
    int channels;
    int bits;
} Frame;

static const uint8_t SAMPLE_SIZES[8] = {0, 8, 12, 0, 16, 20, 24, 0};

static uint8_t crc8_step(uint8_t crc, uint8_t byte)
{
    crc ^= byte;
    for (int bit = 0; bit < 8; bit++) {
        crc = (uint8_t)((crc & 0x80) != 0 ? (crc << 1) ^ 0x07 : crc << 1);
    }
    return crc;
}

static const uint16_t CRC16_TABLE[256] = {
    0x0000, 0x8005, 0x800F, 0x000A, 0x801B, 0x001E, 0x0014, 0x8011, 0x8033, 0x0036, 0x003C, 0x8039,
    0x0028, 0x802D, 0x8027, 0x0022, 0x8063, 0x0066, 0x006C, 0x8069, 0x0078, 0x807D, 0x8077, 0x0072,
    0x0050, 0x8055, 0x805F, 0x005A, 0x804B, 0x004E, 0x0044, 0x8041, 0x80C3, 0x00C6, 0x00CC, 0x80C9,
    0x00D8, 0x80DD, 0x80D7, 0x00D2, 0x00F0, 0x80F5, 0x80FF, 0x00FA, 0x80EB, 0x00EE, 0x00E4, 0x80E1,
    0x00A0, 0x80A5, 0x80AF, 0x00AA, 0x80BB, 0x00BE, 0x00B4, 0x80B1, 0x8093, 0x0096, 0x009C, 0x8099,
    0x0088, 0x808D, 0x8087, 0x0082, 0x8183, 0x0186, 0x018C, 0x8189, 0x0198, 0x819D, 0x8197, 0x0192,
    0x01B0, 0x81B5, 0x81BF, 0x01BA, 0x81AB, 0x01AE, 0x01A4, 0x81A1, 0x01E0, 0x81E5, 0x81EF, 0x01EA,
    0x81FB, 0x01FE, 0x01F4, 0x81F1, 0x81D3, 0x01D6, 0x01DC, 0x81D9, 0x01C8, 0x81CD, 0x81C7, 0x01C2,
    0x0140, 0x8145, 0x814F, 0x014A, 0x815B, 0x015E, 0x0154, 0x8151, 0x8173, 0x0176, 0x017C, 0x8179,
    0x0168, 0x816D, 0x8167, 0x0162, 0x8123, 0x0126, 0x012C, 0x8129, 0x0138, 0x813D, 0x8137, 0x0132,
    0x0110, 0x8115, 0x811F, 0x011A, 0x810B, 0x010E, 0x0104, 0x8101, 0x8303, 0x0306, 0x030C, 0x8309,
    0x0318, 0x831D, 0x8317, 0x0312, 0x0330, 0x8335, 0x833F, 0x033A, 0x832B, 0x032E, 0x0324, 0x8321,
    0x0360, 0x8365, 0x836F, 0x036A, 0x837B, 0x037E, 0x0374, 0x8371, 0x8353, 0x0356, 0x035C, 0x8359,
    0x0348, 0x834D, 0x8347, 0x0342, 0x03C0, 0x83C5, 0x83CF, 0x03CA, 0x83DB, 0x03DE, 0x03D4, 0x83D1,
    0x83F3, 0x03F6, 0x03FC, 0x83F9, 0x03E8, 0x83ED, 0x83E7, 0x03E2, 0x83A3, 0x03A6, 0x03AC, 0x83A9,
    0x03B8, 0x83BD, 0x83B7, 0x03B2, 0x0390, 0x8395, 0x839F, 0x039A, 0x838B, 0x038E, 0x0384, 0x8381,
    0x0280, 0x8285, 0x828F, 0x028A, 0x829B, 0x029E, 0x0294, 0x8291, 0x82B3, 0x02B6, 0x02BC, 0x82B9,
    0x02A8, 0x82AD, 0x82A7, 0x02A2, 0x82E3, 0x02E6, 0x02EC, 0x82E9, 0x02F8, 0x82FD, 0x82F7, 0x02F2,
    0x02D0, 0x82D5, 0x82DF, 0x02DA, 0x82CB, 0x02CE, 0x02C4, 0x82C1, 0x8243, 0x0246, 0x024C, 0x8249,
    0x0258, 0x825D, 0x8257, 0x0252, 0x0270, 0x8275, 0x827F, 0x027A, 0x826B, 0x026E, 0x0264, 0x8261,
    0x0220, 0x8225, 0x822F, 0x022A, 0x823B, 0x023E, 0x0234, 0x8231, 0x8213, 0x0216, 0x021C, 0x8219,
    0x0208, 0x820D, 0x8207, 0x0202,
};

static uint16_t crc16_step(uint16_t crc, uint8_t byte)
{
    return (uint16_t)(crc << 8) ^ CRC16_TABLE[(crc >> 8) ^ byte];
}

static bool refill(FlacStream *s)
{
    uint32_t left = s->source->size - s->position;
    uint32_t room = FLAC_INPUT_BYTES - s->position % FLAC_SECTOR_BYTES;
    uint32_t take = left < room ? left : room;
    s->input_position = 0;
    s->input_length = 0;
    if (take == 0 || !s->source->read(s->source->context, s->position, s->input, take)) {
        s->failed = true;
        return false;
    }
    s->position += take;
    s->input_length = take;
    return true;
}

static uint8_t next_byte(FlacStream *s)
{
    if (s->input_position >= s->input_length && !refill(s)) {
        return 0;
    }
    uint8_t byte = s->input[s->input_position++];
    s->crc = crc16_step(s->crc, byte);
    return byte;
}

static uint32_t read_bits(FlacStream *s, int count)
{
    if (count == 0) {
        return 0;
    }
    if (count > 24) {
        uint32_t high = read_bits(s, count - 16);
        return high << 16 | read_bits(s, 16);
    }
    while (s->cache_bits < count) {
        s->cache |= (uint32_t)next_byte(s) << (24 - s->cache_bits);
        s->cache_bits += 8;
    }
    uint32_t value = s->cache >> (32 - count);
    s->cache <<= count;
    s->cache_bits -= count;
    return value;
}

static int32_t read_signed(FlacStream *s, int count)
{
    uint32_t value = read_bits(s, count);
    if (count == 0 || count == 32) {
        return (int32_t)value;
    }
    uint32_t sign = 1u << (count - 1);
    return (int32_t)((value ^ sign) - sign);
}

static uint32_t read_unary(FlacStream *s)
{
    uint32_t zeros = 0;
    while (!s->failed) {
        if (s->cache_bits == 0) {
            s->cache = (uint32_t)next_byte(s) << 24;
            s->cache_bits = 8;
        }
        if (s->cache == 0) {
            zeros += (uint32_t)s->cache_bits;
            s->cache_bits = 0;
            continue;
        }
        int leading = __builtin_clz(s->cache);
        zeros += (uint32_t)leading;
        s->cache <<= leading + 1;
        s->cache_bits -= leading + 1;
        break;
    }
    return zeros;
}

static void align_to_byte(FlacStream *s)
{
    s->cache = 0;
    s->cache_bits = 0;
}

static uint32_t file_position(const FlacStream *s)
{
    return s->position - (s->input_length - s->input_position);
}

static void move_to(FlacStream *s, uint32_t offset)
{
    s->position = offset <= s->source->size ? offset : s->source->size;
    s->input_length = 0;
    s->input_position = 0;
    align_to_byte(s);
}

static bool read_stream_info(FlacStream *s)
{
    read_bits(s, 16);
    s->max_block = (uint16_t)read_bits(s, 16);
    read_bits(s, 24);
    read_bits(s, 24);
    s->sample_rate = read_bits(s, 20);
    s->channels = (uint8_t)(read_bits(s, 3) + 1);
    s->bits = (uint8_t)(read_bits(s, 5) + 1);
    s->total_samples = (uint64_t)read_bits(s, 4) << 32;
    s->total_samples |= read_bits(s, 32);
    return !s->failed && s->sample_rate != 0 && s->channels <= 2 && s->bits >= 8 &&
           s->bits <= 24 && s->max_block >= 16 && s->max_block <= FLAC_MAX_BLOCK;
}

static uint32_t skip_id3(FlacStream *s)
{
    uint8_t header[10];
    if (s->source->size < 10 || !s->source->read(s->source->context, 0, header, 10) ||
        header[0] != 'I' || header[1] != 'D' || header[2] != '3') {
        return 0;
    }
    uint32_t size = (uint32_t)(header[6] & 0x7F) << 21 | (uint32_t)(header[7] & 0x7F) << 14 |
                    (uint32_t)(header[8] & 0x7F) << 7 | (header[9] & 0x7F);
    return 10 + size + ((header[5] & 0x10) != 0 ? 10 : 0);
}

bool flac_open(FlacStream *stream, const ByteSource *source)
{
    *stream = (FlacStream){.source = source};
    move_to(stream, skip_id3(stream));
    if (read_bits(stream, 32) != 0x664C6143u) {
        return false;
    }
    bool have_info = false;
    for (bool last = false; !last && !stream->failed;) {
        last = read_bits(stream, 1) != 0;
        uint32_t type = read_bits(stream, 7);
        uint32_t length = read_bits(stream, 24);
        uint32_t next = file_position(stream) + length;
        if (type == 0 && length >= 34) {
            have_info = read_stream_info(stream);
        }
        if (next < file_position(stream) || next > source->size) {
            return false;
        }
        move_to(stream, next);
    }
    stream->audio_offset = file_position(stream);
    return have_info && !stream->failed;
}

static bool read_coded_number(FlacStream *s, uint8_t *crc)
{
    uint8_t first = (uint8_t)read_bits(s, 8);
    *crc = crc8_step(*crc, first);
    int extra = 0;
    while (extra < 7 && (first & (0x80 >> extra)) != 0) {
        extra++;
    }
    if (extra == 1 || first == 0xFF) {
        return false;
    }
    for (int index = 1; index < extra; index++) {
        uint8_t byte = (uint8_t)read_bits(s, 8);
        *crc = crc8_step(*crc, byte);
        if ((byte & 0xC0) != 0x80) {
            return false;
        }
    }
    return true;
}

static uint32_t read_header_bytes(FlacStream *s, int count, uint8_t *crc)
{
    uint32_t value = 0;
    for (int index = 0; index < count; index++) {
        uint8_t byte = (uint8_t)read_bits(s, 8);
        *crc = crc8_step(*crc, byte);
        value = value << 8 | byte;
    }
    return value;
}

static int block_size_for(FlacStream *s, uint32_t code, uint8_t *crc)
{
    if (code == 1) {
        return 192;
    }
    if (code >= 2 && code <= 5) {
        return 576 << (code - 2);
    }
    if (code == 6 || code == 7) {
        return (int)read_header_bytes(s, code == 6 ? 1 : 2, crc) + 1;
    }
    return code >= 8 ? 256 << (code - 8) : 0;
}

static bool read_frame_header(FlacStream *s, uint8_t second, Frame *frame)
{
    uint8_t crc = crc8_step(crc8_step(0, 0xFF), second);
    uint32_t sizes = read_header_bytes(s, 1, &crc);
    uint32_t layout = read_header_bytes(s, 1, &crc);
    uint32_t rate_code = sizes & 0xF;
    uint32_t mode = layout >> 4;
    uint32_t size_code = layout >> 1 & 7;
    if ((layout & 1) != 0 || rate_code == 15 || mode > CHANNELS_MID_SIDE || size_code == 3 ||
        size_code == 7 || !read_coded_number(s, &crc)) {
        return false;
    }
    frame->block_size = block_size_for(s, sizes >> 4, &crc);
    if (rate_code >= 12) {
        read_header_bytes(s, rate_code == 12 ? 1 : 2, &crc);
    }
    frame->channel_mode = (int)mode;
    frame->channels = mode < 8 ? (int)mode + 1 : 2;
    frame->bits = size_code != 0 ? SAMPLE_SIZES[size_code] : s->bits;
    uint8_t stored = (uint8_t)read_bits(s, 8);
    return !s->failed && stored == crc && frame->block_size > 0 && frame->channels <= 2 &&
           frame->channels == s->channels;
}

static bool read_residual(FlacStream *s, int32_t *out, int block_size, int order)
{
    int parameter_bits = read_bits(s, 2) == 0 ? 4 : 5;
    if (s->failed) {
        return false;
    }
    int partition_order = (int)read_bits(s, 4);
    int partitions = 1 << partition_order;
    uint32_t escape = (1u << parameter_bits) - 1;
    if ((block_size >> partition_order) << partition_order != block_size ||
        block_size >> partition_order < (partition_order == 0 ? 0 : order) || order > block_size) {
        return false;
    }
    int index = order;
    for (int partition = 0; partition < partitions; partition++) {
        int count = (block_size >> partition_order) - (partition == 0 ? order : 0);
        uint32_t parameter = read_bits(s, parameter_bits);
        if (parameter == escape) {
            int raw_bits = (int)read_bits(s, 5);
            for (int item = 0; item < count; item++) {
                out[index++] = read_signed(s, raw_bits);
            }
            continue;
        }
        for (int item = 0; item < count; item++) {
            uint32_t quotient = read_unary(s);
            if (quotient > 0xFFFFFFFFu >> parameter) {
                return false;
            }
            uint32_t value = quotient << parameter | read_bits(s, (int)parameter);
            out[index++] = (int32_t)(value >> 1) ^ -(int32_t)(value & 1);
        }
        if (s->failed) {
            return false;
        }
    }
    return true;
}

static void restore_fixed_window(int32_t *out, int block_size, int order)
{
    static const int8_t WEIGHTS[5][4] = {
        {0, 0, 0, 0}, {1, 0, 0, 0}, {2, -1, 0, 0}, {3, -3, 1, 0}, {4, -6, 4, -1}};
    for (int index = order; index < block_size; index++) {
        int64_t sum = 0;
        for (int tap = 0; tap < order; tap++) {
            sum += (int64_t)WEIGHTS[order][tap] * out[index - 1 - tap];
        }
        out[index] = (int32_t)(uint32_t)((uint64_t)out[index] + (uint64_t)sum);
    }
}

static void restore_lpc_generic(int32_t *out, int block_size, int order, const int32_t *weights,
                                int shift);

static inline __attribute__((always_inline)) void restore_lpc_wide(int32_t *out, int block_size,
                                                                    int order,
                                                                    const int32_t *weights,
                                                                    int shift)
{
    for (int index = order; index < block_size; index++) {
        int64_t sum = 0;
        for (int tap = 0; tap < order; tap++) {
            sum += (int64_t)weights[tap] * out[index - 1 - tap];
        }
        out[index] = (int32_t)(uint32_t)((uint64_t)out[index] + (uint64_t)(sum >> shift));
    }
}

static void restore_lpc_narrow(int32_t *out, int block_size, int order, const int32_t *weights,
                               int shift)
{
    for (int index = order; index < block_size; index++) {
        uint32_t sum = 0;
        for (int tap = 0; tap < order; tap++) {
            sum += (uint32_t)weights[tap] * (uint32_t)out[index - 1 - tap];
        }
        out[index] = (int32_t)((uint32_t)out[index] + (uint32_t)((int32_t)sum >> shift));
    }
}

static int bits_for_order(int order)
{
    int bits = 0;
    while ((1 << bits) < order) {
        bits++;
    }
    return bits;
}

static void restore_lpc_window(int32_t *out, int block_size, int order, const int32_t *weights,
                               int shift, int sample_bits, int precision)
{
    if (sample_bits + precision + bits_for_order(order) <= 32) {
        restore_lpc_narrow(out, block_size, order, weights, shift);
        return;
    }
    switch (order) {
    case 8:
        restore_lpc_wide(out, block_size, 8, weights, shift);
        return;
    case 12:
        restore_lpc_wide(out, block_size, 12, weights, shift);
        return;
    default:
        break;
    }
    restore_lpc_generic(out, block_size, order, weights, shift);
}

static void restore_lpc_generic(int32_t *out, int block_size, int order, const int32_t *weights,
                                int shift)
{
    for (int index = order; index < block_size; index++) {
        int64_t sum = 0;
        for (int tap = 0; tap < order; tap++) {
            sum += (int64_t)weights[tap] * out[index - 1 - tap];
        }
        out[index] = (int32_t)(uint32_t)((uint64_t)out[index] + (uint64_t)(sum >> shift));
    }
}

static int window_count(int start, int block_size)
{
    return block_size - start < WINDOW_SAMPLES ? block_size - start : WINDOW_SAMPLES;
}

static void copy_samples(int32_t *to, const int32_t *from, int count)
{
    for (int index = 0; index < count; index++) {
        to[index] = from[index];
    }
}

static void restore_fixed(int32_t *out, int block_size, int order)
{
    int32_t window[MAX_LPC_ORDER + WINDOW_SAMPLES];
    if (order == 0) {
        return;
    }
    for (int start = order; start < block_size; start += WINDOW_SAMPLES) {
        int count = window_count(start, block_size);
        copy_samples(window, out + start - order, order + count);
        restore_fixed_window(window, order + count, order);
        copy_samples(out + start, window + order, count);
    }
}

static void restore_lpc(int32_t *out, int block_size, int order, const int32_t *weights, int shift,
                        int sample_bits, int precision)
{
    int32_t window[MAX_LPC_ORDER + WINDOW_SAMPLES];
    for (int start = order; start < block_size; start += WINDOW_SAMPLES) {
        int count = window_count(start, block_size);
        copy_samples(window, out + start - order, order + count);
        restore_lpc_window(window, order + count, order, weights, shift, sample_bits, precision);
        copy_samples(out + start, window + order, count);
    }
}

static bool read_lpc(FlacStream *s, int32_t *out, int block_size, int order, int bits)
{
    int32_t weights[MAX_LPC_ORDER];
    for (int index = 0; index < order; index++) {
        out[index] = read_signed(s, bits);
    }
    int precision = (int)read_bits(s, 4) + 1;
    int shift = read_signed(s, 5);
    if (precision == 16 || shift < 0) {
        return false;
    }
    for (int index = 0; index < order; index++) {
        weights[index] = read_signed(s, precision);
    }
    if (!read_residual(s, out, block_size, order)) {
        return false;
    }
    restore_lpc(out, block_size, order, weights, shift, bits, precision);
    return true;
}

static bool read_fixed(FlacStream *s, int32_t *out, int block_size, int order, int bits)
{
    for (int index = 0; index < order; index++) {
        out[index] = read_signed(s, bits);
    }
    if (!read_residual(s, out, block_size, order)) {
        return false;
    }
    restore_fixed(out, block_size, order);
    return true;
}

static bool read_subframe(FlacStream *s, int32_t *out, int block_size, int bits)
{
    uint32_t header = read_bits(s, 8);
    uint32_t type = header >> 1 & 0x3F;
    int wasted = 0;
    if ((header & 0x80) != 0) {
        return false;
    }
    if ((header & 1) != 0) {
        wasted = (int)read_unary(s) + 1;
        if (wasted >= bits) {
            return false;
        }
        bits -= wasted;
    }
    bool decoded = true;
    if (type == 0) {
        int32_t value = read_signed(s, bits);
        for (int index = 0; index < block_size; index++) {
            out[index] = value;
        }
    } else if (type == 1) {
        for (int index = 0; index < block_size; index++) {
            out[index] = read_signed(s, bits);
        }
    } else if (type >= 8 && type <= 12) {
        decoded = (int)type - 8 <= block_size && read_fixed(s, out, block_size, (int)type - 8, bits);
    } else if (type >= 32) {
        decoded = (int)type - 31 <= block_size && read_lpc(s, out, block_size, (int)type - 31, bits);
    } else {
        decoded = false;
    }
    for (int index = 0; wasted != 0 && decoded && index < block_size; index++) {
        out[index] = (int32_t)((uint32_t)out[index] << wasted);
    }
    return decoded && !s->failed;
}

static void undo_stereo(int mode, int32_t *left, int32_t *right, int block_size)
{
    for (int index = 0; index < block_size; index++) {
        uint32_t first = (uint32_t)left[index];
        uint32_t second = (uint32_t)right[index];
        if (mode == CHANNELS_LEFT_SIDE) {
            right[index] = (int32_t)(first - second);
        } else if (mode == CHANNELS_SIDE_RIGHT) {
            left[index] = (int32_t)(first + second);
        } else {
            int32_t side = right[index];
            int32_t mid = (int32_t)(first << 1 | (second & 1));
            left[index] = (mid + side) >> 1;
            right[index] = (mid - side) >> 1;
        }
    }
}

static bool find_sync(FlacStream *s, uint8_t *second)
{
    uint8_t previous = 0;
    for (uint32_t scanned = 0; scanned < RESYNC_LIMIT; scanned++) {
        if (file_position(s) >= s->source->size) {
            return false;
        }
        s->crc = 0;
        if (previous == 0xFF) {
            s->crc = crc16_step(0, 0xFF);
        }
        uint8_t byte = next_byte(s);
        if (s->failed) {
            return false;
        }
        if (previous == 0xFF && (byte & 0xFE) == 0xF8) {
            *second = byte;
            return true;
        }
        previous = byte;
    }
    return false;
}

static bool read_frame(FlacStream *s, uint8_t second, int32_t *left, int32_t *right, int capacity,
                       int *block_size)
{
    Frame frame;
    if (!read_frame_header(s, second, &frame) || frame.block_size > capacity) {
        return false;
    }
    bool side_first = frame.channel_mode == CHANNELS_SIDE_RIGHT;
    bool side_second = frame.channel_mode == CHANNELS_LEFT_SIDE ||
                       frame.channel_mode == CHANNELS_MID_SIDE;
    if (!read_subframe(s, left, frame.block_size, frame.bits + (side_first ? 1 : 0))) {
        return false;
    }
    if (frame.channels == 2 &&
        !read_subframe(s, right, frame.block_size, frame.bits + (side_second ? 1 : 0))) {
        return false;
    }
    align_to_byte(s);
    read_bits(s, 16);
    if (s->failed || s->crc != 0) {
        return false;
    }
    if (frame.channel_mode >= CHANNELS_LEFT_SIDE) {
        undo_stereo(frame.channel_mode, left, right, frame.block_size);
    } else if (frame.channels == 1) {
        for (int index = 0; index < frame.block_size; index++) {
            right[index] = left[index];
        }
    }
    *block_size = frame.block_size;
    return true;
}

int flac_read_block(FlacStream *stream, int32_t *left, int32_t *right, int capacity)
{
    for (int attempt = 0; attempt < 64; attempt++) {
        uint8_t second;
        align_to_byte(stream);
        if (!find_sync(stream, &second)) {
            return stream->failed ? FLAC_ERROR : FLAC_END;
        }
        uint32_t after_sync = file_position(stream);
        int block_size = 0;
        if (read_frame(stream, second, left, right, capacity, &block_size)) {
            return block_size;
        }
        if (stream->failed) {
            return FLAC_ERROR;
        }
        move_to(stream, after_sync);
    }
    return FLAC_ERROR;
}

void flac_seek_bytes(FlacStream *stream, uint32_t offset)
{
    uint32_t end = stream->source->size;
    uint32_t wanted = offset < stream->audio_offset ? stream->audio_offset : offset;
    stream->failed = false;
    move_to(stream, wanted < end ? wanted : end);
}
