#include "alac.h"

#include <stddef.h>
#include <string.h>

enum {
    CONFIG_BYTES = 24,
    MAX_PACKET_BYTES = 1 << 24,
    MAX_ELEMENTS = 64,
    MAX_ORDER = 31,
    WINDOW_SAMPLES = 256,
    ORDER_FIRST_DIFFERENCE = 31,
    ELEMENT_SINGLE = 0,
    ELEMENT_PAIR = 1,
    ELEMENT_DATA_STREAM = 4,
    ELEMENT_FILL = 6,
    ELEMENT_END = 7,
    MAX_PREFIX = 9,
    HISTORY_SHIFT = 9,
    HISTORY_LIMIT = 0xFFFF,
    ZERO_RUN_HISTORY = 128,
    ZERO_RUN_MAX_BITS = 16,
    ADAPT_CAP = 1 << 26,
    MAX_RICE_K = 24
};

typedef struct Channel {
    uint8_t order;
    uint8_t shift;
    uint8_t factor;
    int16_t coefs[MAX_ORDER];
} Channel;

static uint32_t read_be32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) | ((uint32_t)bytes[2] << 8) |
           bytes[3];
}

static int32_t extend(uint32_t value, int bits)
{
    return (int32_t)(value << (32 - bits)) >> (32 - bits);
}

static int log2_floor(uint32_t value)
{
    return value == 0 ? 0 : 31 - __builtin_clz(value);
}

static bool load_window(AlacDecoder *d)
{
    uint32_t cursor = d->window_start + d->window_length;
    uint32_t remaining = d->packet_end - cursor;
    uint32_t take = remaining < ALAC_WINDOW_BYTES ? remaining : ALAC_WINDOW_BYTES;
    d->window_start = cursor;
    d->window_length = 0;
    d->window_position = 0;
    if (take == 0 || !d->source->read(d->source->context, cursor, d->window, take)) {
        return false;
    }
    d->window_length = take;
    return true;
}

static void fill_available(AlacDecoder *d)
{
    while (d->cache_bits <= 24) {
        if (d->window_position >= d->window_length && !load_window(d)) {
            break;
        }
        d->cache = (d->cache << 8) | d->window[d->window_position++];
        d->cache_bits += 8;
    }
}

static void fill(AlacDecoder *d, int needed)
{
    fill_available(d);
    if (d->cache_bits < needed) {
        d->failed = true;
        d->cache <<= needed - d->cache_bits;
        d->cache_bits = needed;
    }
}

static uint32_t peek_bits(const AlacDecoder *d, int count)
{
    uint32_t mask = (1u << count) - 1;
    if (d->cache_bits < count) {
        return (d->cache << (count - d->cache_bits)) & mask;
    }
    return (d->cache >> (d->cache_bits - count)) & mask;
}

static void consume_bits(AlacDecoder *d, int count)
{
    if (count > d->cache_bits) {
        d->failed = true;
        d->cache_bits = 0;
        return;
    }
    d->cache_bits -= count;
}

static uint32_t get_bits(AlacDecoder *d, int count)
{
    if (count == 0) {
        return 0;
    }
    fill(d, count);
    uint32_t value = peek_bits(d, count);
    d->cache_bits -= count;
    return value;
}

static uint32_t bit_position(const AlacDecoder *d)
{
    return (d->window_start + d->window_position - d->packet_start) * 8 -
           (uint32_t)d->cache_bits;
}

static void seek_bits(AlacDecoder *d, uint32_t position)
{
    uint32_t byte = d->packet_start + (position >> 3);
    if (byte > d->packet_end) {
        d->failed = true;
        return;
    }
    if (byte >= d->window_start && byte - d->window_start <= d->window_length) {
        d->window_position = byte - d->window_start;
    } else {
        d->window_start = byte;
        d->window_length = 0;
        d->window_position = 0;
    }
    d->cache = 0;
    d->cache_bits = 0;
    get_bits(d, (int)(position & 7));
}

static void skip_bytes(AlacDecoder *d, uint32_t count)
{
    uint32_t position = bit_position(d);
    uint32_t size = d->packet_end - d->packet_start;
    if (count > size) {
        d->failed = true;
        return;
    }
    seek_bits(d, position + count * 8);
}

static void begin_packet(AlacDecoder *d, uint32_t offset, uint32_t size)
{
    d->failed = false;
    d->packet_start = offset;
    d->packet_end = offset + size;
    d->window_start = offset;
    d->window_length = 0;
    d->window_position = 0;
    d->cache = 0;
    d->cache_bits = 0;
}

static uint32_t read_symbol(AlacDecoder *d, uint32_t k, int max_bits)
{
    fill_available(d);
    uint32_t inverted = ~peek_bits(d, MAX_PREFIX) & ((1u << MAX_PREFIX) - 1);
    uint32_t ones = inverted == 0 ? MAX_PREFIX : (uint32_t)__builtin_clz(inverted) - 23;
    if (ones == MAX_PREFIX) {
        consume_bits(d, MAX_PREFIX);
        return get_bits(d, max_bits);
    }
    consume_bits(d, (int)ones + 1);
    uint32_t value = ones * ((1u << k) - 1);
    if (k >= 2) {
        fill_available(d);
        uint32_t extra = peek_bits(d, (int)k);
        if (extra >= 2) {
            value += extra - 1;
            consume_bits(d, (int)k);
        } else {
            consume_bits(d, (int)k - 1);
        }
    }
    return value;
}

static void read_residuals(AlacDecoder *d, int32_t *out, uint32_t count, uint32_t multiplier,
                           int bits)
{
    uint32_t history = d->rice_mb;
    uint32_t sign_modifier = 0;
    uint32_t index = 0;
    while (index < count) {
        uint32_t k = (uint32_t)log2_floor((history >> HISTORY_SHIFT) + 3);
        k = k < d->rice_kb ? k : d->rice_kb;
        k = k < MAX_RICE_K ? k : MAX_RICE_K;
        uint32_t value = read_symbol(d, k, bits) + sign_modifier;
        int32_t delta = (int32_t)((value + 1) >> 1);
        out[index++] = (value & 1) != 0 ? -delta : delta;
        history += value * multiplier - ((history * multiplier) >> HISTORY_SHIFT);
        if (value > HISTORY_LIMIT) {
            history = HISTORY_LIMIT;
        }
        sign_modifier = 0;
        if (history < ZERO_RUN_HISTORY && index < count) {
            uint32_t run_k = (uint32_t)(7 - log2_floor(history)) + ((history + 16) >> 6);
            run_k = run_k < d->rice_kb ? run_k : d->rice_kb;
            uint32_t run = read_symbol(d, run_k, ZERO_RUN_MAX_BITS);
            if (run > count - index) {
                d->failed = true;
                return;
            }
            memset(out + index, 0, run * sizeof(int32_t));
            index += run;
            sign_modifier = 1;
            history = 0;
        }
        if (d->failed) {
            return;
        }
    }
}

static inline __attribute__((always_inline)) uint32_t adapt_scale(uint32_t magnitude, uint32_t shift)
{
    uint32_t scaled = magnitude >> shift;
    return scaled < ADAPT_CAP ? scaled : ADAPT_CAP;
}

static inline __attribute__((always_inline)) void adapt(int32_t *coefs, const int32_t *recent,
                                                        int32_t base, uint32_t order,
                                                        uint32_t shift, int32_t error)
{
    int32_t remaining = error;
    if (error > 0) {
#pragma GCC unroll 8
        for (uint32_t j = 0; j < order; j++) {
            uint32_t index = order - 1 - j;
            int32_t difference = (int32_t)((uint32_t)base - (uint32_t)recent[-(int32_t)index]);
            if (difference != 0) {
                uint32_t magnitude =
                    difference < 0 ? 0u - (uint32_t)difference : (uint32_t)difference;
                coefs[index] = (int16_t)(coefs[index] + (difference < 0 ? 1 : -1));
                remaining -= (int32_t)(adapt_scale(magnitude, shift) * (j + 1));
                if (remaining <= 0) {
                    return;
                }
            }
        }
        return;
    }
    uint32_t round_up = (1u << shift) - 1;
#pragma GCC unroll 8
    for (uint32_t j = 0; j < order; j++) {
        uint32_t index = order - 1 - j;
        int32_t difference = (int32_t)((uint32_t)base - (uint32_t)recent[-(int32_t)index]);
        if (difference != 0) {
            uint32_t magnitude = difference < 0 ? 0u - (uint32_t)difference : (uint32_t)difference;
            coefs[index] = (int16_t)(coefs[index] + (difference < 0 ? -1 : 1));
            remaining += (int32_t)(adapt_scale(magnitude + round_up, shift) * (j + 1));
            if (remaining >= 0) {
                return;
            }
        }
    }
}

static inline __attribute__((always_inline)) void predict_run(int32_t *buffer, uint32_t count,
                                                              int16_t *stored, uint32_t order,
                                                              uint32_t shift, int bits)
{
    int32_t coefs[MAX_ORDER];
#pragma GCC unroll 8
    for (uint32_t k = 0; k < order; k++) {
        coefs[k] = stored[k];
    }
    uint32_t rounding = shift != 0 ? 1u << (shift - 1) : 0;
    for (uint32_t i = order + 1; i < count; i++) {
        const int32_t *recent = buffer + i - 1;
        int32_t base = buffer[i - order - 1];
        uint32_t sum = rounding;
#pragma GCC unroll 8
        for (uint32_t k = 0; k < order; k++) {
            sum += (uint32_t)coefs[k] * ((uint32_t)recent[-(int32_t)k] - (uint32_t)base);
        }
        int32_t error = buffer[i];
        uint32_t predicted = (uint32_t)base + (uint32_t)((int32_t)sum >> shift);
        buffer[i] = extend(predicted + (uint32_t)error, bits);
        if (error != 0) {
            adapt(coefs, recent, base, order, shift, error);
        }
    }
#pragma GCC unroll 8
    for (uint32_t k = 0; k < order; k++) {
        stored[k] = (int16_t)coefs[k];
    }
}

static void predict_any(int32_t *buffer, uint32_t count, Channel *channel, int bits)
{
    uint32_t order = channel->order;
    uint32_t shift = channel->shift;
    uint32_t rounding = shift != 0 ? 1u << (shift - 1) : 0;
    int16_t *coefs = channel->coefs;
    for (uint32_t i = order + 1; i < count; i++) {
        const int32_t *recent = buffer + i - 1;
        int32_t base = buffer[i - order - 1];
        uint32_t sum = rounding;
        for (uint32_t k = 0; k < order; k++) {
            sum += (uint32_t)(int32_t)coefs[k] * ((uint32_t)recent[-(int32_t)k] - (uint32_t)base);
        }
        int32_t error = buffer[i];
        uint32_t predicted = (uint32_t)base + (uint32_t)((int32_t)sum >> shift);
        buffer[i] = extend(predicted + (uint32_t)error, bits);
        int32_t remaining = error;
        for (uint32_t j = 0; j < order && (error > 0 ? remaining > 0 : remaining < 0); j++) {
            uint32_t index = order - 1 - j;
            int32_t difference = (int32_t)((uint32_t)base - (uint32_t)recent[-(int32_t)index]);
            if (difference == 0) {
                continue;
            }
            uint32_t magnitude = difference < 0 ? 0u - (uint32_t)difference : (uint32_t)difference;
            coefs[index] = (int16_t)(coefs[index] + ((error > 0) == (difference < 0) ? 1 : -1));
            uint32_t round_up = error > 0 ? 0 : (1u << shift) - 1;
            int32_t cut = (int32_t)(adapt_scale(magnitude + round_up, shift) * (j + 1));
            remaining = error > 0 ? remaining - cut : remaining + cut;
        }
    }
}

static void predict_window(int32_t *buffer, uint32_t count, Channel *channel, int bits)
{
    if (channel->order == 4) {
        predict_run(buffer, count, channel->coefs, 4, channel->shift, bits);
    } else if (channel->order == 8) {
        predict_run(buffer, count, channel->coefs, 8, channel->shift, bits);
    } else {
        predict_any(buffer, count, channel, bits);
    }
}

static void copy_samples(int32_t *to, const int32_t *from, uint32_t count)
{
    for (uint32_t index = 0; index < count; index++) {
        to[index] = from[index];
    }
}

static void predict(int32_t *buffer, uint32_t count, Channel *channel, int bits)
{
    uint32_t order = channel->order;
    if (order == 0) {
        return;
    }
    buffer[0] = extend((uint32_t)buffer[0], bits);
    if (order == ORDER_FIRST_DIFFERENCE) {
        for (uint32_t i = 1; i < count; i++) {
            buffer[i] = extend((uint32_t)buffer[i] + (uint32_t)buffer[i - 1], bits);
        }
        return;
    }
    uint32_t warmup = order < count - 1 ? order : count - 1;
    for (uint32_t i = 1; i <= warmup; i++) {
        buffer[i] = extend((uint32_t)buffer[i] + (uint32_t)buffer[i - 1], bits);
    }
    int32_t window[MAX_ORDER + 1 + WINDOW_SAMPLES];
    for (uint32_t start = order + 1; start < count; start += WINDOW_SAMPLES) {
        uint32_t chunk = count - start < WINDOW_SAMPLES ? count - start : WINDOW_SAMPLES;
        copy_samples(window, buffer + start - order - 1, order + 1 + chunk);
        predict_window(window, order + 1 + chunk, channel, bits);
        copy_samples(buffer + start, window + order + 1, chunk);
    }
}

static void unmix(int32_t *left, int32_t *right, uint32_t count, uint32_t mix_bits,
                  int32_t mix_res)
{
    for (uint32_t i = 0; i < count; i++) {
        int32_t side = right[i];
        int32_t adjusted =
            (int32_t)((uint32_t)left[i] - (uint32_t)(int32_t)(((int64_t)side * mix_res) >> mix_bits));
        left[i] = (int32_t)((uint32_t)adjusted + (uint32_t)side);
        right[i] = adjusted;
    }
}

static void apply_shift(AlacDecoder *d, int32_t *const *planes, uint32_t channels, uint32_t count,
                        uint32_t shift_bits)
{
    for (uint32_t i = 0; i < count; i++) {
        for (uint32_t c = 0; c < channels; c++) {
            uint32_t extra = get_bits(d, (int)shift_bits);
            planes[c][i] = (int32_t)(((uint32_t)planes[c][i] << shift_bits) | extra);
        }
    }
}

static void read_channel(AlacDecoder *d, Channel *channel)
{
    get_bits(d, 4);
    channel->shift = (uint8_t)get_bits(d, 4);
    channel->factor = (uint8_t)get_bits(d, 3);
    channel->order = (uint8_t)get_bits(d, 5);
    for (uint32_t i = 0; i < channel->order; i++) {
        channel->coefs[i] = (int16_t)get_bits(d, 16);
    }
}

static int read_escape(AlacDecoder *d, int32_t *left, int32_t *right, uint32_t count)
{
    int bits = d->bits;
    for (uint32_t i = 0; i < count; i++) {
        left[i] = extend(get_bits(d, bits), bits);
        if (d->channels == 2) {
            right[i] = extend(get_bits(d, bits), bits);
        }
    }
    return d->failed ? ALAC_ERROR : (int)count;
}

static int decode_audio(AlacDecoder *d, int32_t *left, int32_t *right, int capacity)
{
    uint32_t channels = d->channels;
    get_bits(d, 12);
    bool partial = get_bits(d, 1) != 0;
    uint32_t shift_bytes = get_bits(d, 2);
    bool escape = get_bits(d, 1) != 0;
    uint32_t count = d->frame_length;
    if (partial) {
        count = get_bits(d, 16) << 16;
        count |= get_bits(d, 16);
    }
    if (d->failed || count == 0 || count > d->frame_length || count > (uint32_t)capacity) {
        return ALAC_ERROR;
    }
    int result = (int)count;
    if (escape) {
        result = read_escape(d, left, right, count);
    } else {
        uint32_t shift_bits = shift_bytes * 8;
        if (shift_bits >= d->bits) {
            return ALAC_ERROR;
        }
        uint32_t mix_bits = get_bits(d, 8);
        int32_t mix_res = (int8_t)get_bits(d, 8);
        Channel params[2];
        for (uint32_t c = 0; c < channels; c++) {
            read_channel(d, &params[c]);
            if (params[c].shift > 15) {
                return ALAC_ERROR;
            }
        }
        uint32_t shift_position = bit_position(d);
        seek_bits(d, shift_position + shift_bits * channels * count);
        int bits = (int)(d->bits - shift_bits) + (channels == 2 ? 1 : 0);
        int32_t *planes[2] = {left, right};
        for (uint32_t c = 0; c < channels; c++) {
            uint32_t multiplier = ((uint32_t)d->rice_pb * params[c].factor) / 4;
            read_residuals(d, planes[c], count, multiplier, bits);
            predict(planes[c], count, &params[c], bits);
        }
        if (channels == 2 && mix_res != 0) {
            if (mix_bits > 31) {
                return ALAC_ERROR;
            }
            unmix(left, right, count, mix_bits, mix_res);
        }
        if (shift_bits != 0 && !d->failed) {
            uint32_t end_position = bit_position(d);
            seek_bits(d, shift_position);
            apply_shift(d, planes, channels, count, shift_bits);
            seek_bits(d, end_position);
        }
        if (d->failed) {
            result = ALAC_ERROR;
        }
    }
    if (result > 0 && channels == 1) {
        memcpy(right, left, (uint32_t)result * sizeof(int32_t));
    }
    return result;
}

bool alac_configure(AlacDecoder *decoder, const ByteSource *source, const uint8_t *config,
                    uint32_t config_length)
{
    if (config_length < CONFIG_BYTES) {
        return false;
    }
    uint32_t frame_length = read_be32(config);
    uint8_t bits = config[5];
    uint8_t channels = config[9];
    uint32_t sample_rate = read_be32(config + 20);
    if (frame_length == 0 || frame_length > ALAC_MAX_BLOCK || channels < 1 || channels > 2 ||
        (bits != 16 && bits != 20 && bits != 24) || sample_rate == 0) {
        return false;
    }
    memset(decoder, 0, sizeof(*decoder));
    decoder->source = source;
    decoder->sample_rate = sample_rate;
    decoder->frame_length = frame_length;
    decoder->channels = channels;
    decoder->bits = bits;
    decoder->rice_pb = config[6];
    decoder->rice_mb = config[7];
    decoder->rice_kb = config[8];
    return true;
}

int alac_decode_packet(AlacDecoder *decoder, uint32_t offset, uint32_t size, int32_t *left,
                       int32_t *right, int capacity)
{
    if (size == 0 || size > MAX_PACKET_BYTES || offset > decoder->source->size ||
        size > decoder->source->size - offset || capacity <= 0) {
        return ALAC_ERROR;
    }
    begin_packet(decoder, offset, size);
    for (int element = 0; element < MAX_ELEMENTS; element++) {
        uint32_t tag = get_bits(decoder, 3);
        get_bits(decoder, 4);
        if (decoder->failed) {
            return ALAC_ERROR;
        }
        if (tag == ELEMENT_SINGLE || tag == ELEMENT_PAIR) {
            if (tag + 1 != decoder->channels) {
                return ALAC_ERROR;
            }
            return decode_audio(decoder, left, right, capacity);
        }
        if (tag == ELEMENT_DATA_STREAM) {
            bool aligned = get_bits(decoder, 1) != 0;
            uint32_t count = get_bits(decoder, 8);
            if (count == 255) {
                count += get_bits(decoder, 8);
            }
            if (aligned) {
                uint32_t position = bit_position(decoder);
                seek_bits(decoder, (position + 7) & ~7u);
            }
            skip_bytes(decoder, count);
        } else if (tag == ELEMENT_FILL) {
            uint32_t count = get_bits(decoder, 4);
            if (count == 15) {
                count += get_bits(decoder, 8) - 1;
            }
            skip_bytes(decoder, count);
        } else {
            return ALAC_ERROR;
        }
        if (decoder->failed) {
            return ALAC_ERROR;
        }
    }
    return ALAC_ERROR;
}
