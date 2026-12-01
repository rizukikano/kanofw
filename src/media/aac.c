#include "aac.h"

#include <stddef.h>
#include <string.h>

#include "aac_tables.h"

enum {
    SEQUENCE_LONG = 0,
    SEQUENCE_START = 1,
    SEQUENCE_SHORT = 2,
    SEQUENCE_STOP = 3,
    ELEMENT_SINGLE = 0,
    ELEMENT_PAIR = 1,
    ELEMENT_DATA = 4,
    ELEMENT_PROGRAM = 5,
    ELEMENT_FILL = 6,
    ELEMENT_LIMIT = 16,
    BOOK_ZERO = 0,
    BOOK_ESCAPE = 11,
    BOOK_RESERVED = 12,
    BOOK_NOISE = 13,
    BOOK_INTENSITY_OUT = 14,
    BOOK_INTENSITY_IN = 15,
    BOOK_SCALEFACTOR = 0,
    HUFFMAN_MAX_LENGTH = 19,
    SHORT_LINES = 128,
    SHORT_FRAME_START = 448,
    TRANSITION_ZEROS = 448,
    TRANSITION_END = 576,
    FRACTION_BITS = 4,
    OUTPUT_SHIFT = FRACTION_BITS + 1,
    SPECTRUM_LIMIT = 1 << 30,
    POW43_ENTRIES = 1025,
    MAX_QUANTIZED = 8191,
    ESCAPE_PREFIX_LIMIT = 8,
    SCALEFACTOR_OFFSET = 60,
    NOISE_OFFSET = 90,
    NOISE_PCM_BITS = 9,
    NOISE_PCM_OFFSET = 256,
    POSITION_LIMIT = 512,
    LPC_FRACTION = 22,
    TNS_LONG_ORDER = 12,
    TNS_SHORT_ORDER = 7,
    SCALEFACTOR_LIMIT = 255,
    GAIN_OFFSET = 156,
    GAIN_SHIFT = 107,
    FFT_LONG_LOG = 9,
    FFT_SHORT_LOG = 6,
    FFT_TABLE_QUARTER = 256,
    UNIT_MIN_FRAME_BYTES = 1,
    PROFILE_LC = 2,
    PROFILE_EXTENDED = 31,
    CONFIG_BITS_PADDING = 8
};

typedef struct Bits {
    const uint8_t *data;
    uint32_t position;
    uint32_t limit;
} Bits;

static uint32_t be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

static int min_int(int a, int b)
{
    return a < b ? a : b;
}

static int max_int(int a, int b)
{
    return a > b ? a : b;
}

static void advance(Bits *bits, uint32_t count)
{
    bits->position += count;
    if (bits->position > bits->limit) {
        bits->position = bits->limit + 1;
    }
}

static bool overrun(const Bits *bits)
{
    return bits->position > bits->limit;
}

static uint32_t take(Bits *bits, uint32_t count)
{
    if (count == 0) {
        return 0;
    }
    uint32_t word = be32(bits->data + (bits->position >> 3)) << (bits->position & 7);
    advance(bits, count);
    return word >> (32 - count);
}

static uint32_t take_bit(Bits *bits)
{
    uint32_t bit = (bits->data[bits->position >> 3] >> (7 - (bits->position & 7))) & 1u;
    advance(bits, 1);
    return bit;
}

static void align_byte(Bits *bits)
{
    advance(bits, (8 - (bits->position & 7)) & 7);
}

static int huffman(Bits *bits, int book)
{
    const uint8_t *counts = AAC_HUFFMAN_COUNTS[book];
    const uint16_t *symbols = AAC_HUFFMAN_SYMBOLS + AAC_HUFFMAN_START[book];
    uint32_t code = 0;
    uint32_t first = 0;
    uint32_t index = 0;
    for (uint32_t length = 1; length <= HUFFMAN_MAX_LENGTH; length++) {
        code |= take_bit(bits);
        uint32_t count = counts[length];
        if (code - first < count) {
            return symbols[index + code - first];
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return 0;
}

static int32_t clamp_spectrum(int64_t value)
{
    return value > SPECTRUM_LIMIT ? SPECTRUM_LIMIT : value < -SPECTRUM_LIMIT ? -SPECTRUM_LIMIT
                                                                              : (int32_t)value;
}

static int32_t shift_clamp(int64_t value, int shift)
{
    if (shift > 0) {
        if (shift > 62) {
            return 0;
        }
        return clamp_spectrum((value + ((int64_t)1 << (shift - 1))) >> shift);
    }
    int amount = -shift;
    if (value == 0) {
        return 0;
    }
    if (amount > 31 || value > ((int64_t)SPECTRUM_LIMIT >> amount) ||
        value < -((int64_t)SPECTRUM_LIMIT >> amount)) {
        return value > 0 ? SPECTRUM_LIMIT : -SPECTRUM_LIMIT;
    }
    return (int32_t)(value * ((int64_t)1 << amount));
}

static int32_t add_saturated(int32_t a, int32_t b)
{
    int64_t sum = (int64_t)a + b;
    return sum > INT32_MAX ? INT32_MAX : sum < INT32_MIN ? INT32_MIN : (int32_t)sum;
}

static int32_t mul_q31(int32_t value, int32_t factor)
{
    return (int32_t)(((int64_t)value * factor + ((int64_t)1 << 30)) >> 31);
}

static int band_count(const AacStream *stream, int sequence)
{
    return sequence == SEQUENCE_SHORT ? AAC_NUM_SWB_SHORT[stream->rate_index]
                                      : AAC_NUM_SWB_LONG[stream->rate_index];
}

static int band_edge(const AacStream *stream, int sequence, int band)
{
    if (sequence == SEQUENCE_SHORT) {
        return AAC_SWB_SHORT[AAC_RATE_SHORT[stream->rate_index]][band];
    }
    return AAC_SWB_LONG[AAC_RATE_LONG[stream->rate_index]][band];
}

static int window_stride(const AacInfo *info)
{
    return info->sequence == SEQUENCE_SHORT ? SHORT_LINES : 0;
}

static bool parse_config(AacStream *stream)
{
    uint8_t padded[MP4_CONFIG_MAX + CONFIG_BITS_PADDING];
    memset(padded, 0, sizeof padded);
    memcpy(padded, stream->track.config, stream->track.config_length);
    Bits bits = {padded, 0, (uint32_t)stream->track.config_length * 8u};
    uint32_t profile = take(&bits, 5);
    if (profile == PROFILE_EXTENDED) {
        profile = 32 + take(&bits, 6);
    }
    uint32_t rate_index = take(&bits, 4);
    uint32_t channels = take(&bits, 4);
    uint32_t frame_length_flag = take_bit(&bits);
    uint32_t depends_on_core = take_bit(&bits);
    if (overrun(&bits) || profile != PROFILE_LC || rate_index >= 12 || channels < 1 || channels > 2 ||
        frame_length_flag != 0 || depends_on_core != 0) {
        return false;
    }
    stream->rate_index = (uint8_t)rate_index;
    stream->sample_rate = AAC_SAMPLE_RATES[rate_index];
    stream->channels = (uint8_t)channels;
    return true;
}

static bool read_info(AacStream *stream, Bits *bits, AacInfo *info)
{
    take_bit(bits);
    info->sequence = (uint8_t)take(bits, 2);
    info->shape = (uint8_t)take_bit(bits);
    memset(info->group_length, 0, sizeof info->group_length);
    if (info->sequence == SEQUENCE_SHORT) {
        info->max_sfb = (uint8_t)take(bits, 4);
        uint32_t grouping = take(bits, 7);
        info->group_count = 1;
        info->group_length[0] = 1;
        for (int window = 0; window < 7; window++) {
            if ((grouping >> (6 - window)) & 1u) {
                info->group_length[info->group_count - 1]++;
            } else {
                info->group_length[info->group_count++] = 1;
            }
        }
    } else {
        info->max_sfb = (uint8_t)take(bits, 6);
        if (take_bit(bits) != 0) {
            return false;
        }
        info->group_count = 1;
        info->group_length[0] = 1;
    }
    return !overrun(bits) && info->max_sfb <= band_count(stream, info->sequence);
}

static bool read_sections(Bits *bits, AacChannel *channel)
{
    const AacInfo *info = &channel->info;
    uint32_t length_bits = info->sequence == SEQUENCE_SHORT ? 3u : 5u;
    uint32_t escape = (1u << length_bits) - 1u;
    for (int group = 0; group < info->group_count; group++) {
        int band = 0;
        while (band < info->max_sfb) {
            uint32_t book = take(bits, 4);
            uint32_t run = 0;
            uint32_t step;
            do {
                step = take(bits, length_bits);
                run += step;
            } while (step == escape && !overrun(bits));
            if (overrun(bits) || book == BOOK_RESERVED || run > (uint32_t)(info->max_sfb - band)) {
                return false;
            }
            for (uint32_t index = 0; index < run; index++) {
                channel->codebook[group][band++] = (uint8_t)book;
            }
        }
    }
    return true;
}

static bool read_scalefactors(Bits *bits, AacChannel *channel, int global_gain)
{
    const AacInfo *info = &channel->info;
    int gain = global_gain;
    int noise = global_gain - NOISE_OFFSET;
    int position = 0;
    bool noise_first = true;
    for (int group = 0; group < info->group_count; group++) {
        for (int band = 0; band < info->max_sfb; band++) {
            int book = channel->codebook[group][band];
            int value = 0;
            if (book == BOOK_ZERO) {
                value = 0;
            } else if (book >= BOOK_INTENSITY_OUT) {
                position += huffman(bits, BOOK_SCALEFACTOR) - SCALEFACTOR_OFFSET;
                position = max_int(-POSITION_LIMIT, min_int(POSITION_LIMIT, position));
                value = position;
            } else if (book == BOOK_NOISE) {
                if (noise_first) {
                    noise += (int)take(bits, NOISE_PCM_BITS) - NOISE_PCM_OFFSET;
                    noise_first = false;
                } else {
                    noise += huffman(bits, BOOK_SCALEFACTOR) - SCALEFACTOR_OFFSET;
                }
                noise = max_int(-POSITION_LIMIT, min_int(POSITION_LIMIT, noise));
                value = noise;
            } else {
                gain += huffman(bits, BOOK_SCALEFACTOR) - SCALEFACTOR_OFFSET;
                if (gain < 0 || gain > SCALEFACTOR_LIMIT) {
                    return false;
                }
                value = gain;
            }
            channel->scalefactor[group][band] = (int16_t)value;
        }
        if (overrun(bits)) {
            return false;
        }
    }
    return true;
}

static bool read_pulse(Bits *bits, AacStream *stream, AacChannel *channel)
{
    channel->pulse_count = (uint8_t)(take(bits, 2) + 1);
    channel->pulse_start = (uint8_t)take(bits, 6);
    for (int index = 0; index < channel->pulse_count; index++) {
        channel->pulse_offset[index] = (uint8_t)take(bits, 5);
        channel->pulse_amplitude[index] = (uint8_t)take(bits, 4);
    }
    return !overrun(bits) && channel->info.sequence != SEQUENCE_SHORT &&
           channel->pulse_start < band_count(stream, channel->info.sequence);
}

static bool read_tns(Bits *bits, AacChannel *channel)
{
    const AacInfo *info = &channel->info;
    bool is_short = info->sequence == SEQUENCE_SHORT;
    int windows = is_short ? AAC_MAX_WINDOWS : 1;
    channel->tns_count = 0;
    for (int window = 0; window < windows; window++) {
        int filters = (int)take(bits, is_short ? 1u : 2u);
        uint32_t resolution = filters != 0 ? take_bit(bits) + 3u : 3u;
        for (int index = 0; index < filters; index++) {
            AacTnsFilter *filter = &channel->tns[channel->tns_count];
            filter->window = (uint8_t)window;
            filter->length = (uint8_t)take(bits, is_short ? 4u : 6u);
            filter->order = (uint8_t)take(bits, is_short ? 3u : 5u);
            filter->resolution = (uint8_t)resolution;
            filter->direction = 0;
            filter->compress = 0;
            if (filter->order != 0) {
                filter->direction = (uint8_t)take_bit(bits);
                filter->compress = (uint8_t)take_bit(bits);
                uint32_t coefficient_bits = resolution - filter->compress;
                for (int tap = 0; tap < filter->order; tap++) {
                    uint32_t value = take(bits, coefficient_bits);
                    if (tap < AAC_TNS_ORDER) {
                        filter->coefficient[tap] = (uint8_t)value;
                    }
                }
            }
            channel->tns_count++;
        }
        if (overrun(bits)) {
            return false;
        }
    }
    return true;
}

static int read_escape(Bits *bits)
{
    int prefix = 0;
    while (take_bit(bits) != 0) {
        prefix++;
        if (prefix > ESCAPE_PREFIX_LIMIT || overrun(bits)) {
            return -1;
        }
    }
    return (int)(take(bits, (uint32_t)prefix + 4u) + (1u << (prefix + 4)));
}

static bool read_quads(Bits *bits, int32_t *line, int width, int book)
{
    bool is_unsigned = book >= 3;
    int offset = is_unsigned ? 0 : 1;
    for (int index = 0; index < width; index += 4) {
        int symbol = huffman(bits, book);
        int32_t values[4];
        values[0] = symbol / 27 - offset;
        values[1] = symbol / 9 % 3 - offset;
        values[2] = symbol / 3 % 3 - offset;
        values[3] = symbol % 3 - offset;
        for (int lane = 0; lane < 4; lane++) {
            if (is_unsigned && values[lane] != 0 && take_bit(bits) != 0) {
                values[lane] = -values[lane];
            }
            line[index + lane] = values[lane];
        }
    }
    return !overrun(bits);
}

static bool read_pairs(Bits *bits, int32_t *line, int width, int book)
{
    static const uint8_t MODULUS[BOOK_ESCAPE + 1] = {0, 0, 0, 0, 0, 9, 9, 8, 8, 13, 13, 17};
    int modulus = MODULUS[book];
    int offset = book <= 6 ? 4 : 0;
    bool is_unsigned = book >= 7;
    for (int index = 0; index < width; index += 2) {
        int symbol = huffman(bits, book);
        int32_t values[2];
        values[0] = symbol / modulus - offset;
        values[1] = symbol % modulus - offset;
        bool negative[2] = {false, false};
        if (is_unsigned) {
            for (int lane = 0; lane < 2; lane++) {
                negative[lane] = values[lane] != 0 && take_bit(bits) != 0;
            }
        }
        for (int lane = 0; lane < 2; lane++) {
            if (book == BOOK_ESCAPE && values[lane] == 16) {
                int escape = read_escape(bits);
                if (escape < 0) {
                    return false;
                }
                values[lane] = escape;
            }
            line[index + lane] = negative[lane] ? -values[lane] : values[lane];
        }
    }
    return !overrun(bits);
}

static bool read_spectrum(Bits *bits, const AacStream *stream, AacChannel *channel)
{
    const AacInfo *info = &channel->info;
    int stride = window_stride(info);
    int window = 0;
    for (int group = 0; group < info->group_count; group++) {
        for (int band = 0; band < info->max_sfb; band++) {
            int book = channel->codebook[group][band];
            if (book == BOOK_ZERO || book > BOOK_ESCAPE) {
                continue;
            }
            int start = band_edge(stream, info->sequence, band);
            int width = band_edge(stream, info->sequence, band + 1) - start;
            for (int member = 0; member < info->group_length[group]; member++) {
                int32_t *line = channel->spectrum + (window + member) * stride + start;
                bool good = book <= 4 ? read_quads(bits, line, width, book)
                                      : read_pairs(bits, line, width, book);
                if (!good) {
                    return false;
                }
            }
        }
        window += info->group_length[group];
    }
    return true;
}

static void apply_pulses(const AacStream *stream, AacChannel *channel)
{
    int limit = band_edge(stream, channel->info.sequence, channel->info.max_sfb);
    int position = band_edge(stream, channel->info.sequence, channel->pulse_start);
    for (int index = 0; index < channel->pulse_count; index++) {
        position += channel->pulse_offset[index];
        if (position >= limit) {
            return;
        }
        int32_t value = channel->spectrum[position];
        int32_t amplitude = channel->pulse_amplitude[index];
        channel->spectrum[position] = value > 0 ? value + amplitude : value - amplitude;
    }
}

static bool read_channel(AacStream *stream, Bits *bits, int index, bool common_window)
{
    AacChannel *channel = &stream->channel[index];
    int global_gain = (int)take(bits, 8);
    if (!common_window) {
        if (!read_info(stream, bits, &channel->info)) {
            return false;
        }
    } else if (index == 1) {
        channel->info = stream->channel[0].info;
    }
    memset(channel->spectrum, 0, sizeof channel->spectrum);
    channel->pulse_count = 0;
    channel->tns_count = 0;
    if (!read_sections(bits, channel) || !read_scalefactors(bits, channel, global_gain)) {
        return false;
    }
    if (take_bit(bits) != 0 && !read_pulse(bits, stream, channel)) {
        return false;
    }
    if (take_bit(bits) != 0 && !read_tns(bits, channel)) {
        return false;
    }
    if (take_bit(bits) != 0 || overrun(bits)) {
        return false;
    }
    if (!read_spectrum(bits, stream, channel)) {
        return false;
    }
    if (channel->pulse_count != 0) {
        apply_pulses(stream, channel);
    }
    return true;
}

static int32_t dequantize_value(int32_t quantized, int32_t factor, int shift)
{
    uint32_t magnitude = quantized < 0 ? (uint32_t)(-quantized) : (uint32_t)quantized;
    if (magnitude > MAX_QUANTIZED) {
        magnitude = MAX_QUANTIZED;
    }
    uint64_t power;
    int total = shift;
    if (magnitude < POW43_ENTRIES) {
        power = AAC_POW43[magnitude];
    } else {
        uint64_t whole = magnitude >> 3;
        uint64_t part = magnitude & 7u;
        power = 2 * ((8 - part) * AAC_POW43[whole] + part * AAC_POW43[whole + 1]) >> 4;
        total -= 4;
    }
    if (total >= 64) {
        return 0;
    }
    uint64_t scaled = (power * (uint32_t)factor + ((uint64_t)1 << (total - 1))) >> total;
    int32_t result = scaled > SPECTRUM_LIMIT ? SPECTRUM_LIMIT : (int32_t)scaled;
    return quantized < 0 ? -result : result;
}

static void dequantize(const AacStream *stream, AacChannel *channel)
{
    const AacInfo *info = &channel->info;
    int stride = window_stride(info);
    int window = 0;
    for (int group = 0; group < info->group_count; group++) {
        for (int band = 0; band < info->max_sfb; band++) {
            int book = channel->codebook[group][band];
            int start = band_edge(stream, info->sequence, band);
            int width = band_edge(stream, info->sequence, band + 1) - start;
            int gain = channel->scalefactor[group][band] + GAIN_OFFSET;
            int32_t factor = AAC_QUARTER[gain & 3];
            int shift = GAIN_SHIFT - (gain >> 2);
            for (int member = 0; member < info->group_length[group]; member++) {
                int32_t *line = channel->spectrum + (window + member) * stride + start;
                if (book == BOOK_ZERO || book >= BOOK_NOISE) {
                    memset(line, 0, (size_t)width * sizeof line[0]);
                    continue;
                }
                for (int index = 0; index < width; index++) {
                    if (line[index] != 0) {
                        line[index] = dequantize_value(line[index], factor, shift);
                    }
                }
            }
        }
        window += info->group_length[group];
    }
}

static bool band_uses_ms(const AacStream *stream, int group, int band)
{
    return stream->ms_present == 2 || ((stream->ms_used[group] >> band) & 1u) != 0;
}

static void mid_side_stereo(AacStream *stream)
{
    AacChannel *left = &stream->channel[0];
    AacChannel *right = &stream->channel[1];
    const AacInfo *info = &left->info;
    int stride = window_stride(info);
    int window = 0;
    for (int group = 0; group < info->group_count; group++) {
        for (int band = 0; band < info->max_sfb; band++) {
            if (!band_uses_ms(stream, group, band) || left->codebook[group][band] >= BOOK_NOISE ||
                right->codebook[group][band] >= BOOK_NOISE) {
                continue;
            }
            int start = band_edge(stream, info->sequence, band);
            int width = band_edge(stream, info->sequence, band + 1) - start;
            for (int member = 0; member < info->group_length[group]; member++) {
                int offset = (window + member) * stride + start;
                for (int index = 0; index < width; index++) {
                    int32_t a = left->spectrum[offset + index];
                    int32_t b = right->spectrum[offset + index];
                    left->spectrum[offset + index] = clamp_spectrum((int64_t)a + b);
                    right->spectrum[offset + index] = clamp_spectrum((int64_t)a - b);
                }
            }
        }
        window += info->group_length[group];
    }
}

static void intensity_stereo(AacStream *stream)
{
    AacChannel *left = &stream->channel[0];
    AacChannel *right = &stream->channel[1];
    const AacInfo *info = &left->info;
    int stride = window_stride(info);
    int window = 0;
    for (int group = 0; group < info->group_count; group++) {
        for (int band = 0; band < info->max_sfb; band++) {
            int book = right->codebook[group][band];
            if (book < BOOK_INTENSITY_OUT) {
                continue;
            }
            bool inverted = (book == BOOK_INTENSITY_OUT) !=
                            (stream->ms_present == 1 && ((stream->ms_used[group] >> band) & 1u) != 0);
            int gain = 1024 - right->scalefactor[group][band];
            int32_t factor = AAC_QUARTER[gain & 3];
            int shift = 30 - ((gain >> 2) - 256);
            int start = band_edge(stream, info->sequence, band);
            int width = band_edge(stream, info->sequence, band + 1) - start;
            for (int member = 0; member < info->group_length[group]; member++) {
                int offset = (window + member) * stride + start;
                for (int index = 0; index < width; index++) {
                    int32_t value = shift_clamp((int64_t)left->spectrum[offset + index] * factor, shift);
                    right->spectrum[offset + index] = inverted ? -value : value;
                }
            }
        }
        window += info->group_length[group];
    }
}

static uint32_t integer_sqrt(uint64_t value)
{
    uint64_t result = 0;
    uint64_t bit = (uint64_t)1 << 62;
    while (bit > value) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)result;
}

static void draw_noise(AacStream *stream, int16_t *noise, int width)
{
    for (int index = 0; index < width; index++) {
        stream->noise_state = stream->noise_state * 1664525u + 1013904223u;
        noise[index] = (int16_t)(stream->noise_state >> 16);
    }
}

static void scale_noise(const int16_t *noise, int width, int energy, int32_t *line)
{
    uint64_t total = 0;
    for (int index = 0; index < width; index++) {
        total += (uint64_t)((int32_t)noise[index] * noise[index]);
    }
    uint32_t root = integer_sqrt(total);
    if (root == 0) {
        memset(line, 0, (size_t)width * sizeof line[0]);
        return;
    }
    int gain = energy + 1024;
    uint64_t factor = ((uint64_t)AAC_QUARTER[gain & 3] << 16) / root;
    int shift = 46 - ((gain >> 2) - 256 + FRACTION_BITS);
    for (int index = 0; index < width; index++) {
        line[index] = shift_clamp((int64_t)noise[index] * (int64_t)factor, shift);
    }
}

static void substitute_noise(AacStream *stream, int first, int count)
{
    int16_t *noise = stream->noise;
    const AacInfo *info = &stream->channel[first].info;
    int stride = window_stride(info);
    int window = 0;
    for (int group = 0; group < info->group_count; group++) {
        for (int band = 0; band < info->max_sfb; band++) {
            int start = band_edge(stream, info->sequence, band);
            int width = band_edge(stream, info->sequence, band + 1) - start;
            for (int member = 0; member < info->group_length[group]; member++) {
                int offset = (window + member) * stride + start;
                bool drawn = false;
                for (int index = first; index < first + count; index++) {
                    AacChannel *channel = &stream->channel[index];
                    if (channel->codebook[group][band] != BOOK_NOISE) {
                        continue;
                    }
                    bool shared = index == 1 && drawn && stream->ms_present != 0 &&
                                  band_uses_ms(stream, group, band);
                    if (!shared) {
                        draw_noise(stream, noise, width);
                        drawn = true;
                    }
                    scale_noise(noise, width, channel->scalefactor[group][band],
                                channel->spectrum + offset);
                }
            }
        }
        window += info->group_length[group];
    }
}

static void tns_coefficients(const AacTnsFilter *filter, int order, int32_t *lpc)
{
    int32_t reflection[AAC_TNS_ORDER];
    int bits = filter->resolution - filter->compress;
    int half = 1 << (filter->resolution - 1);
    for (int tap = 0; tap < order; tap++) {
        int value = filter->coefficient[tap];
        if ((value >> (bits - 1)) & 1) {
            value -= 1 << bits;
        }
        reflection[tap] = AAC_TNS_COEFFICIENTS[filter->resolution - 3][value + half];
    }
    int32_t work[AAC_TNS_ORDER + 1];
    memset(lpc, 0, (AAC_TNS_ORDER + 1) * sizeof lpc[0]);
    for (int stage = 1; stage <= order; stage++) {
        for (int tap = 1; tap < stage; tap++) {
            int64_t sum = (int64_t)lpc[tap] + (((int64_t)reflection[stage - 1] * lpc[stage - tap]) >> 31);
            work[tap] = (int32_t)(sum > INT32_MAX ? INT32_MAX : sum < INT32_MIN ? INT32_MIN : sum);
        }
        for (int tap = 1; tap < stage; tap++) {
            lpc[tap] = work[tap];
        }
        lpc[stage] = reflection[stage - 1] >> (31 - LPC_FRACTION);
    }
}

static void tns_run(int32_t *line, int size, bool downward, const int32_t *lpc, int order)
{
    for (int step = 0; step < size; step++) {
        int position = downward ? size - 1 - step : step;
        int64_t sum = 0;
        int taps = min_int(order, step);
        for (int tap = 1; tap <= taps; tap++) {
            sum += (int64_t)lpc[tap] * line[downward ? position + tap : position - tap];
        }
        line[position] = clamp_spectrum((int64_t)line[position] -
                                        ((sum + ((int64_t)1 << (LPC_FRACTION - 1))) >> LPC_FRACTION));
    }
}

static void apply_tns(const AacStream *stream, AacChannel *channel)
{
    const AacInfo *info = &channel->info;
    bool is_short = info->sequence == SEQUENCE_SHORT;
    int bands = band_count(stream, info->sequence);
    int maximum_bands = is_short ? AAC_TNS_MAX_BANDS_SHORT[stream->rate_index]
                                 : AAC_TNS_MAX_BANDS_LONG[stream->rate_index];
    int maximum_order = is_short ? TNS_SHORT_ORDER : TNS_LONG_ORDER;
    int stride = window_stride(info);
    int bottom = bands;
    int current_window = -1;
    for (int index = 0; index < channel->tns_count; index++) {
        const AacTnsFilter *filter = &channel->tns[index];
        if (filter->window != current_window) {
            current_window = filter->window;
            bottom = bands;
        }
        int top = bottom;
        bottom = max_int(top - filter->length, 0);
        int order = min_int(filter->order, maximum_order);
        if (order == 0) {
            continue;
        }
        int start = band_edge(stream, info->sequence,
                              min_int(min_int(bottom, maximum_bands), info->max_sfb));
        int end = band_edge(stream, info->sequence, min_int(min_int(top, maximum_bands), info->max_sfb));
        if (end <= start) {
            continue;
        }
        int32_t lpc[AAC_TNS_ORDER + 1];
        tns_coefficients(filter, order, lpc);
        tns_run(channel->spectrum + filter->window * stride + start, end - start,
                filter->direction != 0, lpc, order);
    }
}

static uint32_t reverse_bits(uint32_t value, int count)
{
    value = ((value & 0x55555555u) << 1) | ((value >> 1) & 0x55555555u);
    value = ((value & 0x33333333u) << 2) | ((value >> 2) & 0x33333333u);
    value = ((value & 0x0F0F0F0Fu) << 4) | ((value >> 4) & 0x0F0F0F0Fu);
    value = ((value & 0x00FF00FFu) << 8) | ((value >> 8) & 0x00FF00FFu);
    value = (value << 16) | (value >> 16);
    return value >> (32 - count);
}

static void fft(int32_t *data, int log_size)
{
    uint32_t size = 1u << log_size;
    for (uint32_t half = 1; half < size; half <<= 1) {
        uint32_t stride = FFT_TABLE_QUARTER / half;
        for (uint32_t base = 0; base < size; base += 2 * half) {
            for (uint32_t index = 0; index < half; index++) {
                int64_t cosine = AAC_FFT_TWIDDLE[2 * index * stride];
                int64_t sine = AAC_FFT_TWIDDLE[2 * index * stride + 1];
                int32_t *a = data + 2 * (base + index);
                int32_t *b = a + 2 * half;
                int64_t real = ((int64_t)b[0] * cosine + (int64_t)b[1] * sine + ((int64_t)1 << 30)) >> 31;
                int64_t imag = ((int64_t)b[1] * cosine - (int64_t)b[0] * sine + ((int64_t)1 << 30)) >> 31;
                int64_t a_real = a[0];
                int64_t a_imag = a[1];
                a[0] = (int32_t)((a_real + real + 1) >> 1);
                a[1] = (int32_t)((a_imag + imag + 1) >> 1);
                b[0] = (int32_t)((a_real - real + 1) >> 1);
                b[1] = (int32_t)((a_imag - imag + 1) >> 1);
            }
        }
    }
}

static void transform(const int32_t *spectrum, int32_t *work, int log_quarter, const int32_t *twiddle)
{
    uint32_t quarter = 1u << log_quarter;
    uint32_t half = quarter * 2;
    for (uint32_t index = 0; index < quarter; index++) {
        int64_t real = spectrum[2 * index];
        int64_t imag = spectrum[half - 1 - 2 * index];
        int64_t cosine = twiddle[2 * index];
        int64_t sine = twiddle[2 * index + 1];
        uint32_t target = reverse_bits(index, log_quarter);
        work[2 * target] = (int32_t)((real * cosine + imag * sine + ((int64_t)1 << 30)) >> 31);
        work[2 * target + 1] = (int32_t)((imag * cosine - real * sine + ((int64_t)1 << 30)) >> 31);
    }
    fft(work, log_quarter);
    for (uint32_t index = 0; index < quarter; index++) {
        int64_t real = work[2 * index];
        int64_t imag = work[2 * index + 1];
        int64_t cosine = twiddle[2 * index];
        int64_t sine = twiddle[2 * index + 1];
        work[2 * index] = (int32_t)((real * cosine + imag * sine + ((int64_t)1 << 30)) >> 31);
        work[2 * index + 1] = (int32_t)((imag * cosine - real * sine + ((int64_t)1 << 30)) >> 31);
    }
}

static void build_transition(int32_t *window, const int32_t *rise_short)
{
    for (int index = 0; index < TRANSITION_ZEROS; index++) {
        window[index] = 0;
    }
    for (int index = TRANSITION_ZEROS; index < TRANSITION_END; index++) {
        window[index] = rise_short[index - TRANSITION_ZEROS];
    }
    for (int index = TRANSITION_END; index < AAC_MAX_BLOCK; index++) {
        window[index] = INT32_MAX;
    }
}

static void emit_long(int32_t *out, int32_t *overlap, int index, int32_t first, int32_t second,
                      const int32_t *left, const int32_t *right)
{
    out[index] = add_saturated(overlap[index], mul_q31(first, left[index]));
    overlap[index] = mul_q31(second, right[AAC_MAX_BLOCK - 1 - index]);
}

static void synthesize_long(AacStream *stream, AacChannel *channel, int32_t *out)
{
    const int32_t *left = channel->shape_previous ? AAC_KBD_LONG : AAC_SINE_LONG;
    const int32_t *right = channel->info.shape ? AAC_KBD_LONG : AAC_SINE_LONG;
    transform(channel->spectrum, stream->scratch, FFT_LONG_LOG, AAC_TWIDDLE_LONG);
    if (channel->info.sequence == SEQUENCE_START) {
        build_transition(channel->spectrum, channel->info.shape ? AAC_KBD_SHORT : AAC_SINE_SHORT);
        right = channel->spectrum;
    } else if (channel->info.sequence == SEQUENCE_STOP) {
        build_transition(channel->spectrum, channel->shape_previous ? AAC_KBD_SHORT : AAC_SINE_SHORT);
        left = channel->spectrum;
    }
    const int32_t *work = stream->scratch;
    int quarter = AAC_MAX_BLOCK / 2;
    for (int index = 0; index < quarter; index++) {
        int32_t real = work[2 * index];
        int32_t imag = work[2 * index + 1];
        if (index < quarter / 2) {
            int high = quarter + 2 * index;
            int low = quarter - 1 - 2 * index;
            emit_long(out, channel->overlap, high, imag, -real, left, right);
            emit_long(out, channel->overlap, low, -imag, -real, left, right);
        } else {
            int low = 2 * index - quarter;
            int high = AAC_MAX_BLOCK - 1 - low;
            emit_long(out, channel->overlap, low, real, imag, left, right);
            emit_long(out, channel->overlap, high, -real, imag, left, right);
        }
    }
}

static void accumulate(int32_t *out, int32_t *overlap, int position, int32_t value)
{
    if (position < AAC_MAX_BLOCK) {
        out[position] = add_saturated(out[position], value);
    } else {
        overlap[position - AAC_MAX_BLOCK] = add_saturated(overlap[position - AAC_MAX_BLOCK], value);
    }
}

static void emit_short(int32_t *out, int32_t *overlap, int base, int index, int32_t first,
                       int32_t second, const int32_t *left, const int32_t *right)
{
    accumulate(out, overlap, base + index, mul_q31(first, left[index]));
    accumulate(out, overlap, base + SHORT_LINES + index, mul_q31(second, right[SHORT_LINES - 1 - index]));
}

static void synthesize_short(AacStream *stream, AacChannel *channel, int32_t *out)
{
    const int32_t *rise_previous = channel->shape_previous ? AAC_KBD_SHORT : AAC_SINE_SHORT;
    const int32_t *rise_current = channel->info.shape ? AAC_KBD_SHORT : AAC_SINE_SHORT;
    memcpy(out, channel->overlap, sizeof channel->overlap);
    memset(channel->overlap, 0, sizeof channel->overlap);
    for (int window = 0; window < AAC_MAX_WINDOWS; window++) {
        transform(channel->spectrum + window * SHORT_LINES, stream->scratch, FFT_SHORT_LOG,
                  AAC_TWIDDLE_SHORT);
        const int32_t *left = window == 0 ? rise_previous : rise_current;
        const int32_t *work = stream->scratch;
        int base = SHORT_FRAME_START + SHORT_LINES * window;
        int quarter = SHORT_LINES / 2;
        for (int index = 0; index < quarter; index++) {
            int32_t real = work[2 * index];
            int32_t imag = work[2 * index + 1];
            if (index < quarter / 2) {
                int high = quarter + 2 * index;
                int low = quarter - 1 - 2 * index;
                emit_short(out, channel->overlap, base, high, imag, -real, left, rise_current);
                emit_short(out, channel->overlap, base, low, -imag, -real, left, rise_current);
            } else {
                int low = 2 * index - quarter;
                int high = SHORT_LINES - 1 - low;
                emit_short(out, channel->overlap, base, low, real, imag, left, rise_current);
                emit_short(out, channel->overlap, base, high, -real, imag, left, rise_current);
            }
        }
    }
}

static void synthesize(AacStream *stream, int index, int32_t *out)
{
    AacChannel *channel = &stream->channel[index];
    if (!stream->primed) {
        channel->shape_previous = channel->info.shape;
    }
    if (channel->info.sequence == SEQUENCE_SHORT) {
        synthesize_short(stream, channel, out);
    } else {
        synthesize_long(stream, channel, out);
    }
    channel->shape_previous = channel->info.shape;
}

static void convert_output(int32_t *samples)
{
    for (int index = 0; index < AAC_MAX_BLOCK; index++) {
        int64_t value = ((int64_t)samples[index] + (1 << (OUTPUT_SHIFT - 1))) >> OUTPUT_SHIFT;
        samples[index] = value > 32767 ? 32767 : value < -32768 ? -32768 : (int32_t)value;
    }
}

static void reset_state(AacStream *stream)
{
    for (int index = 0; index < 2; index++) {
        memset(stream->channel[index].overlap, 0, sizeof stream->channel[index].overlap);
    }
    stream->primed = false;
}

static bool read_mask(AacStream *stream, Bits *bits, const AacInfo *info)
{
    stream->ms_present = (uint8_t)take(bits, 2);
    memset(stream->ms_used, 0, sizeof stream->ms_used);
    if (stream->ms_present == 3) {
        return false;
    }
    if (stream->ms_present == 1) {
        for (int group = 0; group < info->group_count; group++) {
            for (int band = 0; band < info->max_sfb; band++) {
                stream->ms_used[group] |= (uint64_t)take_bit(bits) << band;
            }
        }
    }
    return !overrun(bits);
}

static void finish_channels(AacStream *stream, int count, bool common, int32_t *left, int32_t *right)
{
    for (int index = 0; index < count; index++) {
        dequantize(stream, &stream->channel[index]);
    }
    if (common) {
        if (stream->ms_present != 0) {
            mid_side_stereo(stream);
        }
        intensity_stereo(stream);
        substitute_noise(stream, 0, 2);
    } else {
        for (int index = 0; index < count; index++) {
            substitute_noise(stream, index, 1);
        }
    }
    for (int index = 0; index < count; index++) {
        apply_tns(stream, &stream->channel[index]);
    }
    synthesize(stream, 0, left);
    convert_output(left);
    if (count == 2) {
        synthesize(stream, 1, right);
        convert_output(right);
    } else {
        memcpy(right, left, AAC_MAX_BLOCK * sizeof left[0]);
    }
    stream->primed = true;
}

static bool decode_single(AacStream *stream, Bits *bits, int32_t *left, int32_t *right)
{
    take(bits, 4);
    stream->ms_present = 0;
    memset(stream->ms_used, 0, sizeof stream->ms_used);
    if (stream->channels != 1 || !read_channel(stream, bits, 0, false)) {
        return false;
    }
    finish_channels(stream, 1, false, left, right);
    return true;
}

static bool decode_pair(AacStream *stream, Bits *bits, int32_t *left, int32_t *right)
{
    take(bits, 4);
    bool common = take_bit(bits) != 0;
    stream->ms_present = 0;
    memset(stream->ms_used, 0, sizeof stream->ms_used);
    if (stream->channels != 2) {
        return false;
    }
    if (common) {
        if (!read_info(stream, bits, &stream->channel[0].info) || !read_mask(stream, bits, &stream->channel[0].info)) {
            return false;
        }
    }
    if (!read_channel(stream, bits, 0, common) || !read_channel(stream, bits, 1, common)) {
        return false;
    }
    finish_channels(stream, 2, common, left, right);
    return true;
}

static void skip_data_stream(Bits *bits)
{
    take(bits, 4);
    uint32_t aligned = take_bit(bits);
    uint32_t count = take(bits, 8);
    if (count == 255) {
        count += take(bits, 8);
    }
    if (aligned != 0) {
        align_byte(bits);
    }
    advance(bits, count * 8);
}

static void skip_fill(Bits *bits)
{
    uint32_t count = take(bits, 4);
    if (count == 15) {
        count += take(bits, 8) - 1;
    }
    advance(bits, count * 8);
}

static void skip_program_config(Bits *bits)
{
    take(bits, 4 + 2 + 4);
    uint32_t front = take(bits, 4);
    uint32_t side = take(bits, 4);
    uint32_t back = take(bits, 4);
    uint32_t lfe = take(bits, 2);
    uint32_t assoc = take(bits, 3);
    uint32_t coupling = take(bits, 4);
    if (take_bit(bits) != 0) {
        advance(bits, 4);
    }
    if (take_bit(bits) != 0) {
        advance(bits, 4);
    }
    if (take_bit(bits) != 0) {
        advance(bits, 3);
    }
    advance(bits, 5 * (front + side + back) + 4 * lfe + 4 * assoc + 5 * coupling);
    align_byte(bits);
    uint32_t comment = take(bits, 8);
    advance(bits, comment * 8);
}

static bool decode_frame(AacStream *stream, uint32_t size, int32_t *left, int32_t *right)
{
    Bits bits = {stream->frame, 0, size * 8u};
    for (int guard = 0; guard < ELEMENT_LIMIT; guard++) {
        uint32_t element = take(&bits, 3);
        if (element == ELEMENT_SINGLE) {
            return decode_single(stream, &bits, left, right);
        }
        if (element == ELEMENT_PAIR) {
            return decode_pair(stream, &bits, left, right);
        }
        if (element == ELEMENT_DATA) {
            skip_data_stream(&bits);
        } else if (element == ELEMENT_FILL) {
            skip_fill(&bits);
        } else if (element == ELEMENT_PROGRAM) {
            skip_program_config(&bits);
        } else {
            return false;
        }
        if (overrun(&bits)) {
            return false;
        }
    }
    return false;
}

static int decode_unit(AacStream *stream, uint32_t index, int32_t *left, int32_t *right)
{
    uint32_t offset;
    uint32_t size;
    if (!mp4_sample(&stream->track, index, &offset, &size)) {
        return AAC_END;
    }
    if (size < UNIT_MIN_FRAME_BYTES || size > AAC_FRAME_BYTES ||
        !stream->source->read(stream->source->context, offset, stream->frame, size)) {
        reset_state(stream);
        return AAC_ERROR;
    }
    memset(stream->frame + size, 0, AAC_FRAME_PADDING);
    if (!decode_frame(stream, size, left, right)) {
        reset_state(stream);
        return AAC_ERROR;
    }
    return AAC_MAX_BLOCK;
}

bool aac_open(AacStream *stream, const ByteSource *source)
{
    memset(stream, 0, sizeof *stream);
    stream->source = source;
    if (!mp4_open(&stream->track, source) || stream->track.codec != MP4_CODEC_AAC ||
        !parse_config(stream)) {
        return false;
    }
    stream->bits = 16;
    stream->noise_state = 0x1F2E3D4Cu;
    return true;
}

uint32_t aac_duration_ms(const AacStream *stream)
{
    return mp4_duration_ms(&stream->track);
}

void aac_seek_ms(AacStream *stream, uint32_t position_ms)
{
    uint64_t unit = (uint64_t)position_ms * stream->sample_rate / 1000u / AAC_MAX_BLOCK;
    stream->next_unit = unit >= stream->track.sample_count ? stream->track.sample_count : (uint32_t)unit;
    stream->preroll = stream->next_unit > 0 && stream->next_unit < stream->track.sample_count;
    reset_state(stream);
}

int aac_read_block(AacStream *stream, int32_t *left, int32_t *right, int capacity)
{
    if (capacity < AAC_MAX_BLOCK) {
        return AAC_ERROR;
    }
    if (stream->next_unit >= stream->track.sample_count) {
        return AAC_END;
    }
    if (stream->preroll) {
        stream->preroll = false;
        decode_unit(stream, stream->next_unit - 1, left, right);
    }
    int result = decode_unit(stream, stream->next_unit, left, right);
    stream->next_unit = result == AAC_END ? stream->track.sample_count : stream->next_unit + 1;
    return result;
}
