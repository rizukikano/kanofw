#include "mp3.h"

#include <stddef.h>
#include <string.h>

#include "mp3_tables.h"

enum {
    SUBBANDS = 32,
    SLOTS = 18,
    HEADER_BYTES = 4,
    CRC_BYTES = 2,
    RESERVOIR_KEEP = 511,
    SYNC_SEARCH_BYTES = 1 << 20,
    LEAF = 0x8000,
    NO_TABLE = 0xFFFF,
    COUNT1_TABLE_A = 32,
    COUNT1_TABLE_B = 33,
    GAIN_OFFSET = 210,
    MAX_BIG_VALUES = 288,
    POW43_ENTRIES = 1024,
    MODE_JOINT = 1,
    MODE_MONO = 3,
    EXTENSION_INTENSITY = 1,
    EXTENSION_MID_SIDE = 2,
    BLOCK_SHORT = 2,
    MPEG1_ILLEGAL_POSITION = 7,
    LONG_BANDS = 22,
    SHORT_BANDS = 13,
    MIXED_LONG_LINES = 36,
    MIXED_FIRST_SHORT_BAND = 3,
    WIDEST_SHORT_BAND = 66,
    INVERSE_SQRT2_Q30 = 759250125,
    ID3_HEADER_BYTES = 10
};

typedef struct Header {
    uint32_t sample_rate;
    uint32_t frame_bytes;
    uint8_t version;
    uint8_t band_table;
    uint8_t channels;
    uint8_t mode;
    uint8_t mode_extension;
    bool crc;
} Header;

typedef struct Bits {
    const uint8_t *data;
    uint32_t position;
} Bits;

static const uint8_t PRETAB[LONG_BANDS] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                           1, 1, 1, 1, 2, 2, 3, 3, 3, 2, 0};

static int min_int(int a, int b)
{
    return a < b ? a : b;
}

static int max_int(int a, int b)
{
    return a > b ? a : b;
}

static int32_t narrow(int64_t value)
{
    return value > INT32_MAX ? INT32_MAX : value < -INT32_MAX ? -INT32_MAX : (int32_t)value;
}

static int32_t mul30(int32_t value, int32_t factor)
{
    return (int32_t)(((int64_t)value * factor) >> 30);
}

static uint32_t take(Bits *bits, int count)
{
    if (count == 0) {
        return 0;
    }
    const uint8_t *bytes = bits->data + (bits->position >> 3);
    uint32_t word = (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 |
                    bytes[3];
    word <<= bits->position & 7;
    bits->position += (uint32_t)count;
    return word >> (32 - count);
}

static uint32_t take_bit(Bits *bits)
{
    uint32_t bit = (bits->data[bits->position >> 3] >> (7 - (bits->position & 7))) & 1u;
    bits->position++;
    return bit;
}

static bool parse_header(const uint8_t *bytes, Header *header)
{
    static const uint16_t RATES[3] = {44100, 48000, 32000};
    static const uint16_t KBPS[2][15] = {
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},
    };
    if (bytes[0] != 0xFF || (bytes[1] & 0xE0) != 0xE0) {
        return false;
    }
    int version_bits = (bytes[1] >> 3) & 3;
    int layer_bits = (bytes[1] >> 1) & 3;
    int bitrate_index = bytes[2] >> 4;
    int rate_index = (bytes[2] >> 2) & 3;
    if (version_bits == 1 || layer_bits != 1 || bitrate_index == 0 || bitrate_index == 15 ||
        rate_index == 3) {
        return false;
    }
    header->version = version_bits == 3 ? 0 : version_bits == 2 ? 1 : 2;
    header->band_table = (uint8_t)(header->version * 3 + rate_index);
    header->sample_rate = (uint32_t)RATES[rate_index] >> header->version;
    uint32_t bitrate = (uint32_t)KBPS[header->version == 0 ? 0 : 1][bitrate_index] * 1000;
    uint32_t padding = (bytes[2] >> 1) & 1u;
    header->frame_bytes = (header->version == 0 ? 144u : 72u) * bitrate / header->sample_rate + padding;
    header->crc = (bytes[1] & 1) == 0;
    header->mode = bytes[3] >> 6;
    header->mode_extension = (bytes[3] >> 4) & 3;
    header->channels = header->mode == MODE_MONO ? 1 : 2;
    return true;
}

static uint32_t side_info_bytes(const Header *header)
{
    if (header->version == 0) {
        return header->channels == 1 ? 17 : 32;
    }
    return header->channels == 1 ? 9 : 17;
}

static const uint8_t *window(Mp3Stream *stream, uint32_t offset, uint32_t need)
{
    uint32_t size = stream->source->size;
    if (offset > size || need > size - offset || need > MP3_INPUT_BYTES) {
        return NULL;
    }
    if (offset >= stream->input_offset &&
        offset - stream->input_offset + need <= stream->input_length) {
        return stream->input + (offset - stream->input_offset);
    }
    uint32_t length = size - offset < MP3_INPUT_BYTES ? size - offset : MP3_INPUT_BYTES;
    stream->input_length = 0;
    if (!stream->source->read(stream->source->context, offset, stream->input, length)) {
        return NULL;
    }
    stream->input_offset = offset;
    stream->input_length = length;
    return stream->input;
}

static bool find_frame(Mp3Stream *stream, Header *header)
{
    uint32_t size = stream->source->size;
    uint32_t limit = size - stream->position > SYNC_SEARCH_BYTES ? stream->position + SYNC_SEARCH_BYTES
                                                                 : size;
    for (uint32_t offset = stream->position; offset + HEADER_BYTES <= limit; offset++) {
        const uint8_t *bytes = window(stream, offset, HEADER_BYTES);
        if (bytes == NULL) {
            return false;
        }
        if (bytes[0] != 0xFF || !parse_header(bytes, header)) {
            continue;
        }
        if (stream->locked &&
            (header->sample_rate != stream->sample_rate || header->version != stream->version)) {
            continue;
        }
        uint32_t frame = header->frame_bytes;
        if (frame < HEADER_BYTES + side_info_bytes(header) || frame > size - offset) {
            continue;
        }
        bool has_next = size - offset - frame >= HEADER_BYTES;
        bytes = window(stream, offset, has_next ? frame + HEADER_BYTES : frame);
        if (bytes == NULL) {
            return false;
        }
        Header next;
        if (has_next &&
            (!parse_header(bytes + frame, &next) || next.sample_rate != header->sample_rate)) {
            continue;
        }
        stream->position = offset;
        return true;
    }
    return false;
}

static bool read_side_info(Mp3Stream *stream, const Header *header, const uint8_t *data,
                           uint32_t *main_data_begin)
{
    Bits bits = {data, 0};
    bool lsf = header->version != 0;
    int channels = header->channels;
    if (lsf) {
        *main_data_begin = take(&bits, 8);
        take(&bits, channels == 1 ? 1 : 2);
        stream->scfsi[0] = 0;
        stream->scfsi[1] = 0;
    } else {
        *main_data_begin = take(&bits, 9);
        take(&bits, channels == 1 ? 5 : 3);
        for (int ch = 0; ch < channels; ch++) {
            stream->scfsi[ch] = (uint8_t)take(&bits, 4);
        }
    }
    for (int gr = 0; gr < (lsf ? 1 : 2); gr++) {
        for (int ch = 0; ch < channels; ch++) {
            Mp3Granule *granule = &stream->granules[gr][ch];
            granule->part2_3_length = (uint16_t)take(&bits, 12);
            granule->big_values = (uint16_t)take(&bits, 9);
            granule->global_gain = (uint8_t)take(&bits, 8);
            granule->scalefac_compress = (uint16_t)take(&bits, lsf ? 9 : 4);
            granule->window_switching = (uint8_t)take(&bits, 1);
            if (granule->big_values > MAX_BIG_VALUES) {
                return false;
            }
            if (granule->window_switching) {
                granule->block_type = (uint8_t)take(&bits, 2);
                granule->mixed = (uint8_t)take(&bits, 1);
                granule->table_select[0] = (uint8_t)take(&bits, 5);
                granule->table_select[1] = (uint8_t)take(&bits, 5);
                granule->table_select[2] = 0;
                for (int win = 0; win < 3; win++) {
                    granule->subblock_gain[win] = (uint8_t)take(&bits, 3);
                }
                granule->region0_count = 0;
                granule->region1_count = 0;
                if (granule->block_type == 0) {
                    return false;
                }
            } else {
                granule->block_type = 0;
                granule->mixed = 0;
                for (int region = 0; region < 3; region++) {
                    granule->table_select[region] = (uint8_t)take(&bits, 5);
                    granule->subblock_gain[region] = 0;
                }
                granule->region0_count = (uint8_t)take(&bits, 4);
                granule->region1_count = (uint8_t)take(&bits, 3);
            }
            granule->preflag = lsf ? 0 : (uint8_t)take(&bits, 1);
            granule->scalefac_scale = (uint8_t)take(&bits, 1);
            granule->count1_table = (uint8_t)take(&bits, 1);
        }
    }
    return true;
}

static void read_factors_mpeg1(Mp3Stream *stream, Bits *bits, const Mp3Granule *granule, int gr,
                               int ch)
{
    static const uint8_t LENGTHS[16][2] = {{0, 0}, {0, 1}, {0, 2}, {0, 3}, {3, 0}, {1, 1},
                                           {1, 2}, {1, 3}, {2, 1}, {2, 2}, {2, 3}, {3, 1},
                                           {3, 2}, {3, 3}, {4, 2}, {4, 3}};
    static const uint8_t GROUP_END[4] = {6, 11, 16, 21};
    Mp3Channel *channel = &stream->channel[ch];
    int first = LENGTHS[granule->scalefac_compress][0];
    int second = LENGTHS[granule->scalefac_compress][1];
    if (granule->block_type == BLOCK_SHORT) {
        int sfb = 0;
        if (granule->mixed) {
            for (int band = 0; band < 8; band++) {
                channel->long_factors[band] = (uint8_t)take(bits, first);
            }
            sfb = MIXED_FIRST_SHORT_BAND;
        }
        for (; sfb < 12; sfb++) {
            for (int win = 0; win < 3; win++) {
                channel->short_factors[sfb][win] = (uint8_t)take(bits, sfb < 6 ? first : second);
            }
        }
        memset(channel->short_factors[12], 0, 3);
        return;
    }
    int sfb = 0;
    for (int group = 0; group < 4; group++) {
        bool reuse = gr == 1 && (stream->scfsi[ch] & (8 >> group)) != 0;
        for (; sfb < GROUP_END[group]; sfb++) {
            if (!reuse) {
                channel->long_factors[sfb] = (uint8_t)take(bits, group < 2 ? first : second);
            }
        }
    }
    channel->long_factors[21] = 0;
    channel->long_factors[22] = 0;
}

static void read_factors_lsf(Mp3Stream *stream, Bits *bits, Mp3Granule *granule, int ch,
                             bool intensity_channel)
{
    static const uint8_t COUNTS[6][3][4] = {
        {{6, 5, 5, 5}, {9, 9, 9, 9}, {6, 9, 9, 9}},
        {{6, 5, 7, 3}, {9, 9, 12, 6}, {6, 9, 12, 6}},
        {{11, 10, 0, 0}, {18, 18, 0, 0}, {15, 18, 0, 0}},
        {{7, 7, 7, 0}, {12, 12, 12, 0}, {6, 15, 12, 0}},
        {{6, 6, 6, 3}, {12, 9, 9, 6}, {6, 12, 9, 6}},
        {{8, 8, 5, 0}, {15, 12, 9, 0}, {6, 18, 9, 0}},
    };
    enum {
        VALUES = 40
    };
    Mp3Channel *channel = &stream->channel[ch];
    int lengths[4] = {0, 0, 0, 0};
    int set;
    int code = granule->scalefac_compress;
    granule->preflag = 0;
    if (!intensity_channel) {
        if (code < 400) {
            lengths[0] = (code >> 4) / 5;
            lengths[1] = (code >> 4) % 5;
            lengths[2] = (code % 16) >> 2;
            lengths[3] = code % 4;
            set = 0;
        } else if (code < 500) {
            code -= 400;
            lengths[0] = (code >> 2) / 5;
            lengths[1] = (code >> 2) % 5;
            lengths[2] = code % 4;
            set = 1;
        } else {
            code -= 500;
            lengths[0] = code / 3;
            lengths[1] = code % 3;
            granule->preflag = 1;
            set = 2;
        }
    } else {
        code >>= 1;
        if (code < 180) {
            lengths[0] = code / 36;
            lengths[1] = (code % 36) / 6;
            lengths[2] = (code % 36) % 6;
            set = 3;
        } else if (code < 244) {
            code -= 180;
            lengths[0] = (code % 64) >> 4;
            lengths[1] = (code % 16) >> 2;
            lengths[2] = code % 4;
            set = 4;
        } else {
            code -= 244;
            lengths[0] = code / 3;
            lengths[1] = code % 3;
            set = 5;
        }
    }
    int kind = granule->block_type == BLOCK_SHORT ? (granule->mixed ? 2 : 1) : 0;
    uint8_t values[VALUES] = {0};
    uint8_t limits[VALUES] = {0};
    int count = 0;
    for (int group = 0; group < 4; group++) {
        for (int index = 0; index < COUNTS[set][kind][group] && count < VALUES; index++) {
            values[count] = (uint8_t)take(bits, lengths[group]);
            limits[count] = (uint8_t)((1 << lengths[group]) - 1);
            count++;
        }
    }
    memset(channel->long_factors, 0, sizeof channel->long_factors);
    memset(channel->short_factors, 0, sizeof channel->short_factors);
    memset(channel->long_limits, 0, sizeof channel->long_limits);
    memset(channel->short_limits, 0, sizeof channel->short_limits);
    int next = 0;
    int first_short = 0;
    if (kind != 1) {
        int bands = kind == 0 ? 21 : 6;
        for (int sfb = 0; sfb < bands; sfb++) {
            channel->long_factors[sfb] = values[next];
            channel->long_limits[sfb] = limits[next];
            next++;
        }
        first_short = MIXED_FIRST_SHORT_BAND;
    }
    if (kind != 0) {
        for (int sfb = first_short; sfb < 12; sfb++) {
            for (int win = 0; win < 3; win++) {
                channel->short_factors[sfb][win] = values[next];
                channel->short_limits[sfb][win] = limits[next];
                next++;
            }
        }
    }
}

static int decode_symbol(Bits *bits, const uint16_t *tree)
{
    uint32_t node = 0;
    do {
        node = tree[node] + take_bit(bits);
    } while ((tree[node] & LEAF) == 0);
    return tree[node] & 0xFF;
}

static int32_t signed_value(Bits *bits, int value, int linbits)
{
    if (linbits != 0 && value == 15) {
        value += (int)take(bits, linbits);
    }
    return value != 0 && take_bit(bits) != 0 ? -value : value;
}

static void region_bounds(const Mp3Stream *stream, const Mp3Granule *granule, int bounds[3])
{
    const uint16_t *long_bands = MP3_LONG_BANDS[stream->band_table];
    int big = granule->big_values * 2;
    int first;
    int second;
    if (granule->window_switching) {
        first = granule->block_type == BLOCK_SHORT ? 3 * MP3_SHORT_BANDS[stream->band_table][3]
                                                   : long_bands[8];
        second = MP3_LINES;
    } else {
        int first_band = granule->region0_count + 1;
        int second_band = first_band + granule->region1_count + 1;
        first = long_bands[min_int(first_band, LONG_BANDS)];
        second = long_bands[min_int(second_band, LONG_BANDS)];
    }
    bounds[0] = min_int(first, big);
    bounds[1] = min_int(second, big);
    bounds[2] = big;
}

static void read_huffman(Mp3Stream *stream, Bits *bits, const Mp3Granule *granule, int ch,
                         uint32_t end)
{
    Mp3Channel *channel = &stream->channel[ch];
    int32_t *lines = channel->lines;
    int bounds[3];
    region_bounds(stream, granule, bounds);
    int line = 0;
    for (int region = 0; region < 3; region++) {
        int table = granule->table_select[region];
        uint16_t start = MP3_HUFFMAN_START[table];
        if (start == NO_TABLE) {
            for (; line < bounds[region]; line++) {
                lines[line] = 0;
            }
            continue;
        }
        const uint16_t *tree = MP3_HUFFMAN + start;
        int linbits = MP3_LINBITS[table];
        while (line < bounds[region] && bits->position < end) {
            int symbol = decode_symbol(bits, tree);
            lines[line++] = signed_value(bits, symbol >> 4, linbits);
            lines[line++] = signed_value(bits, symbol & 15, linbits);
        }
    }
    const uint16_t *tree =
        MP3_HUFFMAN + MP3_HUFFMAN_START[granule->count1_table ? COUNT1_TABLE_B : COUNT1_TABLE_A];
    while (line + 4 <= MP3_LINES && bits->position < end) {
        int symbol = decode_symbol(bits, tree);
        int32_t quad[4];
        for (int index = 0; index < 4; index++) {
            quad[index] = signed_value(bits, (symbol >> (3 - index)) & 1, 0);
        }
        if (bits->position > end) {
            break;
        }
        memcpy(lines + line, quad, sizeof quad);
        line += 4;
    }
    while (line > 0 && lines[line - 1] == 0) {
        line--;
    }
    channel->nonzero = (uint16_t)line;
    for (; line < MP3_LINES; line++) {
        lines[line] = 0;
    }
    bits->position = end;
}

static uint64_t large_power(uint32_t magnitude)
{
    uint64_t target = (uint64_t)magnitude << 48;
    uint64_t root = 0;
    for (uint64_t bit = 1u << 20; bit != 0; bit >>= 1) {
        uint64_t candidate = root | bit;
        if (candidate * candidate * candidate <= target) {
            root = candidate;
        }
    }
    return magnitude * root;
}

static int32_t scale_line(int32_t value, int exponent)
{
    if (value == 0) {
        return 0;
    }
    uint32_t magnitude = value < 0 ? (uint32_t)-value : (uint32_t)value;
    uint64_t power = magnitude < POW43_ENTRIES ? MP3_POW43[magnitude] : large_power(magnitude);
    uint64_t scaled = power * (uint32_t)MP3_QUARTER[exponent & 3];
    int shift = 16 - (exponent >> 2);
    uint64_t result = shift >= 63 ? 0 : shift >= 0 ? scaled >> shift : UINT64_MAX;
    int32_t limited = result > INT32_MAX ? INT32_MAX : (int32_t)result;
    return value < 0 ? -limited : limited;
}

static int long_band_count(const Mp3Stream *stream, const Mp3Granule *granule)
{
    if (granule->block_type != BLOCK_SHORT) {
        return LONG_BANDS;
    }
    if (!granule->mixed) {
        return 0;
    }
    const uint16_t *long_bands = MP3_LONG_BANDS[stream->band_table];
    int count = 0;
    while (long_bands[count + 1] <= MIXED_LONG_LINES) {
        count++;
    }
    return count;
}

static void requantize(Mp3Stream *stream, const Mp3Granule *granule, int ch)
{
    Mp3Channel *channel = &stream->channel[ch];
    const uint16_t *long_bands = MP3_LONG_BANDS[stream->band_table];
    const uint8_t *short_bands = MP3_SHORT_BANDS[stream->band_table];
    int32_t *lines = channel->lines;
    int count = channel->nonzero;
    int gain = granule->global_gain - GAIN_OFFSET;
    int step = 1 + granule->scalefac_scale;
    int long_count = long_band_count(stream, granule);
    for (int sfb = 0; sfb < long_count && long_bands[sfb] < count; sfb++) {
        int factor = channel->long_factors[sfb] + (granule->preflag ? PRETAB[sfb] : 0);
        int exponent = gain - (factor << step);
        int end = min_int(long_bands[sfb + 1], count);
        for (int line = long_bands[sfb]; line < end; line++) {
            lines[line] = scale_line(lines[line], exponent);
        }
    }
    if (granule->block_type != BLOCK_SHORT) {
        return;
    }
    for (int sfb = granule->mixed ? MIXED_FIRST_SHORT_BAND : 0; sfb < SHORT_BANDS; sfb++) {
        int width = short_bands[sfb + 1] - short_bands[sfb];
        int start = 3 * short_bands[sfb];
        if (start >= count) {
            break;
        }
        for (int win = 0; win < 3; win++) {
            int exponent = gain - 8 * granule->subblock_gain[win] -
                           (channel->short_factors[sfb][win] << step);
            int first = start + win * width;
            int end = min_int(first + width, count);
            for (int line = first; line < end; line++) {
                lines[line] = scale_line(lines[line], exponent);
            }
        }
    }
}

static void mid_side(Mp3Stream *stream, int from, int to)
{
    int32_t *left = stream->channel[0].lines;
    int32_t *right = stream->channel[1].lines;
    for (int line = from; line < to; line++) {
        int64_t mid = left[line];
        int64_t side = right[line];
        left[line] = narrow(((mid + side) * INVERSE_SQRT2_Q30) >> 30);
        right[line] = narrow(((mid - side) * INVERSE_SQRT2_Q30) >> 30);
    }
}

static int32_t quarter_steps_down(int32_t value, int steps)
{
    int exponent = -steps;
    return (int32_t)(((int64_t)value * MP3_QUARTER[exponent & 3]) >> (28 - (exponent >> 2)));
}

static void intensity_band(Mp3Stream *stream, const Mp3Granule *right_granule, int from, int to,
                           int position, int limit, bool with_mid_side)
{
    int32_t *left = stream->channel[0].lines;
    int32_t *right = stream->channel[1].lines;
    bool lsf = stream->version != 0;
    bool illegal = lsf ? position == limit : position >= MPEG1_ILLEGAL_POSITION;
    if (illegal) {
        if (with_mid_side) {
            mid_side(stream, from, to);
        }
        return;
    }
    if (!lsf) {
        for (int line = from; line < to; line++) {
            int32_t value = left[line];
            left[line] = mul30(value, MP3_INTENSITY[position][0]);
            right[line] = mul30(value, MP3_INTENSITY[position][1]);
        }
        return;
    }
    int steps = ((position + 1) >> 1) * ((right_granule->scalefac_compress & 1) + 1);
    for (int line = from; line < to; line++) {
        int32_t value = left[line];
        int32_t reduced = quarter_steps_down(value, steps);
        left[line] = (position & 1) != 0 ? reduced : value;
        right[line] = (position & 1) != 0 ? value : reduced;
    }
}

static void stereo(Mp3Stream *stream, const Header *header, int gr)
{
    if (header->mode != MODE_JOINT) {
        return;
    }
    Mp3Channel *left = &stream->channel[0];
    Mp3Channel *right = &stream->channel[1];
    bool with_mid_side = (header->mode_extension & EXTENSION_MID_SIDE) != 0;
    int top = max_int(left->nonzero, right->nonzero);
    if ((header->mode_extension & EXTENSION_INTENSITY) == 0) {
        if (with_mid_side) {
            mid_side(stream, 0, top);
            left->nonzero = (uint16_t)top;
            right->nonzero = (uint16_t)top;
        }
        return;
    }
    const Mp3Granule *granule = &stream->granules[gr][1];
    const uint16_t *long_bands = MP3_LONG_BANDS[stream->band_table];
    const uint8_t *short_bands = MP3_SHORT_BANDS[stream->band_table];
    int bound = right->nonzero;
    int long_count = long_band_count(stream, granule);
    for (int sfb = 0; sfb < long_count; sfb++) {
        int from = long_bands[sfb];
        int to = long_bands[sfb + 1];
        int source = sfb < 21 ? sfb : 20;
        if (from >= bound) {
            intensity_band(stream, granule, from, to, right->long_factors[source],
                           right->long_limits[source], with_mid_side);
        } else if (with_mid_side) {
            mid_side(stream, from, to);
        }
    }
    if (granule->block_type == BLOCK_SHORT) {
        for (int sfb = granule->mixed ? MIXED_FIRST_SHORT_BAND : 0; sfb < SHORT_BANDS; sfb++) {
            int width = short_bands[sfb + 1] - short_bands[sfb];
            int from = 3 * short_bands[sfb];
            int source = sfb < 12 ? sfb : 11;
            if (from < bound) {
                if (with_mid_side) {
                    mid_side(stream, from, from + 3 * width);
                }
                continue;
            }
            for (int win = 0; win < 3; win++) {
                intensity_band(stream, granule, from + win * width, from + (win + 1) * width,
                               right->short_factors[source][win], right->short_limits[source][win],
                               with_mid_side);
            }
        }
    }
    left->nonzero = MP3_LINES;
    right->nonzero = MP3_LINES;
}

static void reorder(Mp3Stream *stream, const Mp3Granule *granule, int ch)
{
    if (granule->block_type != BLOCK_SHORT) {
        return;
    }
    const uint8_t *short_bands = MP3_SHORT_BANDS[stream->band_table];
    Mp3Channel *channel = &stream->channel[ch];
    int32_t *lines = channel->lines;
    int count = channel->nonzero;
    int32_t ordered[3 * WIDEST_SHORT_BAND];
    for (int sfb = granule->mixed ? MIXED_FIRST_SHORT_BAND : 0; sfb < SHORT_BANDS; sfb++) {
        int width = short_bands[sfb + 1] - short_bands[sfb];
        int32_t *band = lines + 3 * short_bands[sfb];
        if (3 * short_bands[sfb] >= count) {
            break;
        }
        channel->nonzero = (uint16_t)(3 * short_bands[sfb + 1]);
        for (int win = 0; win < 3; win++) {
            for (int index = 0; index < width; index++) {
                ordered[index * 3 + win] = band[win * width + index];
            }
        }
        memcpy(band, ordered, (size_t)(3 * width) * sizeof ordered[0]);
    }
}

static void reduce_aliasing(Mp3Channel *channel, const Mp3Granule *granule)
{
    int boundaries = granule->block_type == BLOCK_SHORT ? (granule->mixed ? 1 : 0) : SUBBANDS - 1;
    int last = min_int(boundaries, (channel->nonzero + 7) / SLOTS);
    int32_t *lines = channel->lines;
    for (int sb = 1; sb <= last; sb++) {
        for (int index = 0; index < 8; index++) {
            int lower = SLOTS * sb - 1 - index;
            int upper = SLOTS * sb + index;
            int64_t a = lines[lower];
            int64_t b = lines[upper];
            lines[lower] = narrow((a * MP3_ALIAS_CS[index] - b * MP3_ALIAS_CA[index]) >> 30);
            lines[upper] = narrow((b * MP3_ALIAS_CS[index] + a * MP3_ALIAS_CA[index]) >> 30);
        }
    }
    if (last >= 1) {
        channel->nonzero = (uint16_t)max_int(channel->nonzero, min_int(MP3_LINES, SLOTS * last + 8));
    }
}

static void imdct_long(const int32_t *in, int32_t *out, int window_type)
{
    const int32_t *window = MP3_IMDCT_WINDOW[window_type];
    for (int index = 0; index < 9; index++) {
        const int32_t *first_row = MP3_IMDCT_LONG[index];
        const int32_t *second_row = MP3_IMDCT_LONG[9 + index];
        int64_t first_sum = 0;
        int64_t second_sum = 0;
        for (int k = 0; k < SLOTS; k++) {
            first_sum += (int64_t)(in[k] >> 3) * first_row[k];
            second_sum += (int64_t)(in[k] >> 3) * second_row[k];
        }
        int32_t first = narrow(first_sum >> 27);
        int32_t second = narrow(second_sum >> 27);
        out[index] = mul30(first, window[index]);
        out[17 - index] = -mul30(first, window[17 - index]);
        out[18 + index] = mul30(second, window[18 + index]);
        out[35 - index] = mul30(second, window[35 - index]);
    }
}

static void imdct_short(const int32_t *in, int32_t *out)
{
    memset(out, 0, 36 * sizeof out[0]);
    for (int win = 0; win < 3; win++) {
        for (int index = 0; index < 12; index++) {
            int64_t sum = 0;
            for (int m = 0; m < 6; m++) {
                sum += (int64_t)(in[win + 3 * m] >> 1) * MP3_IMDCT_SHORT[index][m];
            }
            int32_t *target = &out[6 + 6 * win + index];
            *target = narrow(*target + (sum >> 29));
        }
    }
}

static void hybrid(Mp3Channel *channel, const Mp3Granule *granule)
{
    int active = (channel->nonzero + SLOTS - 1) / SLOTS;
    for (int sb = 0; sb < SUBBANDS; sb++) {
        int32_t *lines = channel->lines + SLOTS * sb;
        int32_t *overlap = channel->overlap + SLOTS * sb;
        if (sb >= active) {
            memcpy(lines, overlap, SLOTS * sizeof lines[0]);
            memset(overlap, 0, SLOTS * sizeof overlap[0]);
        } else {
            int32_t out[36];
            bool is_long = granule->block_type != BLOCK_SHORT || (granule->mixed && sb < 2);
            if (is_long) {
                imdct_long(lines, out, granule->mixed && sb < 2 ? 0 : granule->block_type);
            } else {
                imdct_short(lines, out);
            }
            for (int index = 0; index < SLOTS; index++) {
                lines[index] = narrow((int64_t)out[index] + overlap[index]);
                overlap[index] = out[SLOTS + index];
            }
        }
        if ((sb & 1) != 0) {
            for (int index = 1; index < SLOTS; index += 2) {
                lines[index] = -lines[index];
            }
        }
    }
}

static void matrix(const int32_t *lines, int slot, int32_t *vector)
{
    int32_t sums[16];
    int32_t differences[16];
    for (int k = 0; k < 16; k++) {
        int32_t low = lines[k * SLOTS + slot] >> 4;
        int32_t high = lines[(31 - k) * SLOTS + slot] >> 4;
        sums[k] = low + high;
        differences[k] = low - high;
    }
    int32_t spectrum[SUBBANDS];
    for (int j = 0; j < 16; j++) {
        int64_t even = 0;
        int64_t odd = 0;
        for (int k = 0; k < 16; k++) {
            even += (int64_t)sums[k] * MP3_DCT_EVEN[j][k];
            odd += (int64_t)differences[k] * MP3_DCT_ODD[j][k];
        }
        spectrum[2 * j] = narrow(even >> 28);
        spectrum[2 * j + 1] = narrow(odd >> 28);
    }
    for (int index = 0; index < 16; index++) {
        vector[index] = spectrum[16 + index];
    }
    vector[16] = 0;
    for (int index = 17; index < 48; index++) {
        vector[index] = -spectrum[48 - index];
    }
    for (int index = 48; index < 64; index++) {
        vector[index] = -spectrum[index - 48];
    }
}

static int32_t to_pcm(int64_t sum)
{
    int64_t sample = (sum + (1 << 26)) >> 27;
    return sample > INT16_MAX ? INT16_MAX : sample < INT16_MIN ? INT16_MIN : (int32_t)sample;
}

static void synthesize(Mp3Channel *channel, int32_t *pcm)
{
    for (int slot = 0; slot < SLOTS; slot++) {
        channel->slot = (channel->slot - 1) & 15;
        int newest = channel->slot;
        matrix(channel->lines, slot, channel->synthesis + 64 * newest);
        const int32_t *taps[16];
        for (int index = 0; index < 8; index++) {
            taps[2 * index] = channel->synthesis + 64 * ((newest + 2 * index) & 15);
            taps[2 * index + 1] = channel->synthesis + 64 * ((newest + 2 * index + 1) & 15) + 32;
        }
        for (int j = 0; j < SUBBANDS; j++) {
            const int32_t *window = MP3_SYNTH_WINDOW + j;
            int64_t sum = 0;
            for (int index = 0; index < 16; index++) {
                sum += (int64_t)window[32 * index] * taps[index][j];
            }
            pcm[slot * SUBBANDS + j] = to_pcm(sum);
        }
    }
}

static bool store_main_data(Mp3Stream *stream, const uint8_t *data, uint32_t length,
                            uint32_t main_data_begin, uint32_t *start)
{
    if (length > MP3_RESERVOIR_BYTES - RESERVOIR_KEEP) {
        stream->reservoir_length = 0;
        return false;
    }
    if (stream->reservoir_length + length > MP3_RESERVOIR_BYTES) {
        uint32_t keep = stream->reservoir_length < RESERVOIR_KEEP ? stream->reservoir_length
                                                                  : RESERVOIR_KEEP;
        memmove(stream->reservoir, stream->reservoir + stream->reservoir_length - keep, keep);
        stream->reservoir_length = keep;
    }
    bool enough = main_data_begin <= stream->reservoir_length;
    *start = stream->reservoir_length - (enough ? main_data_begin : 0);
    memcpy(stream->reservoir + stream->reservoir_length, data, length);
    stream->reservoir_length += length;
    memset(stream->reservoir + stream->reservoir_length, 0, MP3_RESERVOIR_PADDING);
    return enough;
}

static int decode_frame(Mp3Stream *stream, const Header *header, const uint8_t *frame,
                        int32_t *left, int32_t *right)
{
    uint32_t side_offset = HEADER_BYTES + (header->crc ? CRC_BYTES : 0);
    uint32_t main_offset = side_offset + side_info_bytes(header);
    uint32_t main_data_begin = 0;
    uint32_t start = 0;
    if (main_offset > header->frame_bytes ||
        !read_side_info(stream, header, frame + side_offset, &main_data_begin)) {
        return 0;
    }
    if (!store_main_data(stream, frame + main_offset, header->frame_bytes - main_offset,
                         main_data_begin, &start)) {
        return 0;
    }
    bool lsf = header->version != 0;
    int granules = lsf ? 1 : 2;
    int channels = header->channels;
    bool intensity = header->mode == MODE_JOINT &&
                     (header->mode_extension & EXTENSION_INTENSITY) != 0;
    Bits bits = {stream->reservoir, start * 8};
    int32_t *output[2] = {left, right};
    for (int gr = 0; gr < granules; gr++) {
        for (int ch = 0; ch < channels; ch++) {
            Mp3Granule *granule = &stream->granules[gr][ch];
            uint32_t end = bits.position + granule->part2_3_length;
            if (end > stream->reservoir_length * 8) {
                return 0;
            }
            if (lsf) {
                read_factors_lsf(stream, &bits, granule, ch, intensity && ch == 1);
            } else {
                read_factors_mpeg1(stream, &bits, granule, gr, ch);
            }
            read_huffman(stream, &bits, granule, ch, end);
            requantize(stream, granule, ch);
        }
        if (channels == 2) {
            stereo(stream, header, gr);
        }
        for (int ch = 0; ch < channels; ch++) {
            const Mp3Granule *granule = &stream->granules[gr][ch];
            Mp3Channel *channel = &stream->channel[ch];
            reorder(stream, granule, ch);
            reduce_aliasing(channel, granule);
            hybrid(channel, granule);
            synthesize(channel, output[ch] + gr * MP3_LINES);
        }
        if (channels == 1) {
            memcpy(right + gr * MP3_LINES, left + gr * MP3_LINES, MP3_LINES * sizeof left[0]);
        }
    }
    return granules * MP3_LINES;
}

static void reset_decoder(Mp3Stream *stream)
{
    stream->reservoir_length = 0;
    for (int ch = 0; ch < 2; ch++) {
        memset(stream->channel[ch].lines, 0, MP3_LINES * sizeof(int32_t));
        memset(stream->channel[ch].overlap, 0, MP3_LINES * sizeof(int32_t));
        memset(stream->channel[ch].synthesis, 0, MP3_SYNTHESIS_WORDS * sizeof(int32_t));
    }
}

static bool is_info_frame(const Header *header, const uint8_t *frame)
{
    uint32_t offset = HEADER_BYTES + side_info_bytes(header);
    if (offset + 4 > header->frame_bytes) {
        return false;
    }
    return memcmp(frame + offset, "Xing", 4) == 0 || memcmp(frame + offset, "Info", 4) == 0;
}

bool mp3_open(Mp3Stream *stream, const ByteSource *source, Mp3Work *work)
{
    memset(stream, 0, sizeof *stream);
    stream->source = source;
    for (int ch = 0; ch < 2; ch++) {
        stream->channel[ch].lines = work->lines[ch];
        stream->channel[ch].overlap = work->overlap[ch];
        stream->channel[ch].synthesis = work->history[ch];
    }
    reset_decoder(stream);
    const uint8_t *tag = window(stream, 0, ID3_HEADER_BYTES);
    if (tag != NULL && memcmp(tag, "ID3", 3) == 0) {
        uint32_t length = (uint32_t)(tag[6] & 0x7F) << 21 | (uint32_t)(tag[7] & 0x7F) << 14 |
                          (uint32_t)(tag[8] & 0x7F) << 7 | (uint32_t)(tag[9] & 0x7F);
        uint32_t skip = ID3_HEADER_BYTES + length + ((tag[5] & 0x10) != 0 ? ID3_HEADER_BYTES : 0);
        stream->position = skip < source->size ? skip : source->size;
    }
    Header header;
    if (!find_frame(stream, &header)) {
        return false;
    }
    stream->sample_rate = header.sample_rate;
    stream->version = header.version;
    stream->band_table = header.band_table;
    stream->channels = header.channels;
    stream->bits = 16;
    stream->locked = true;
    const uint8_t *frame = window(stream, stream->position, header.frame_bytes);
    if (frame != NULL && is_info_frame(&header, frame)) {
        stream->position += header.frame_bytes;
    }
    stream->audio_offset = stream->position;
    return true;
}

void mp3_seek_bytes(Mp3Stream *stream, uint32_t offset)
{
    uint32_t end = stream->source->size;
    uint32_t wanted = offset < stream->audio_offset ? stream->audio_offset : offset;
    stream->position = wanted < end ? wanted : end;
    reset_decoder(stream);
}

int mp3_read_block(Mp3Stream *stream, int32_t *left, int32_t *right, int capacity)
{
    if (!stream->locked || capacity < MP3_MAX_BLOCK) {
        return MP3_ERROR;
    }
    for (;;) {
        Header header;
        if (!find_frame(stream, &header)) {
            return MP3_END;
        }
        const uint8_t *frame = window(stream, stream->position, header.frame_bytes);
        if (frame == NULL) {
            return MP3_END;
        }
        stream->position += header.frame_bytes;
        int count = decode_frame(stream, &header, frame, left, right);
        if (count > 0) {
            return count;
        }
    }
}
