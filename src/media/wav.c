#include "wav.h"

#include <stddef.h>
#include <string.h>

enum {
    RIFF_HEADER = 12,
    CHUNK_HEADER = 8,
    FORMAT_PCM = 1,
    FORMAT_EXTENSIBLE = 0xFFFE,
    FORMAT_BYTES = 16,
    EXTENSIBLE_BYTES = 40,
    SUBFORMAT_OFFSET = 24,
    MAX_CHUNKS = 64
};

static uint32_t le16(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8;
}

static uint32_t le32(const uint8_t *bytes)
{
    return le16(bytes) | le16(bytes + 2) << 16;
}

static bool read_at(const ByteSource *source, uint32_t offset, void *buffer, uint32_t length)
{
    return offset <= source->size && length <= source->size - offset &&
           source->read(source->context, offset, buffer, length);
}

static bool read_format(WavStream *stream, uint32_t offset, uint32_t size)
{
    uint8_t format[EXTENSIBLE_BYTES];
    uint32_t take = size < sizeof format ? size : sizeof format;
    if (size < FORMAT_BYTES || !read_at(stream->source, offset, format, take)) {
        return false;
    }
    uint32_t kind = le16(format);
    if (kind == FORMAT_EXTENSIBLE && take >= SUBFORMAT_OFFSET + 2) {
        kind = le16(format + SUBFORMAT_OFFSET);
    }
    stream->channels = (uint8_t)le16(format + 2);
    stream->sample_rate = le32(format + 4);
    uint32_t block_align = le16(format + 12);
    uint32_t bits = le16(format + 14);
    bool whole_bytes = bits == 8 || bits == 16 || bits == 24 || bits == 32;
    if (kind != FORMAT_PCM || le16(format + 2) < 1 || le16(format + 2) > 2 || !whole_bytes ||
        stream->sample_rate == 0 || block_align != stream->channels * bits / 8) {
        return false;
    }
    stream->bits = (uint8_t)bits;
    stream->frame_bytes = (uint8_t)block_align;
    return true;
}

bool wav_open(WavStream *stream, const ByteSource *source)
{
    uint8_t header[RIFF_HEADER];
    memset(stream, 0, offsetof(WavStream, input));
    stream->source = source;
    if (!read_at(source, 0, header, sizeof header) || memcmp(header, "RIFF", 4) != 0 ||
        memcmp(header + 8, "WAVE", 4) != 0) {
        return false;
    }
    uint32_t offset = RIFF_HEADER;
    bool have_format = false;
    for (int chunk = 0; chunk < MAX_CHUNKS; chunk++) {
        uint8_t head[CHUNK_HEADER];
        if (!read_at(source, offset, head, sizeof head)) {
            return false;
        }
        uint32_t size = le32(head + 4);
        uint32_t body = offset + CHUNK_HEADER;
        if (memcmp(head, "fmt ", 4) == 0) {
            have_format = read_format(stream, body, size);
            if (!have_format) {
                return false;
            }
        } else if (memcmp(head, "data", 4) == 0) {
            if (!have_format) {
                return false;
            }
            uint32_t available = source->size - body;
            uint32_t bytes = size < available ? size : available;
            stream->data_offset = body;
            stream->data_bytes = bytes - bytes % stream->frame_bytes;
            return stream->data_bytes > 0;
        }
        if (size > source->size - body) {
            return false;
        }
        offset = body + size + (size & 1u);
    }
    return false;
}

uint32_t wav_total_frames(const WavStream *stream)
{
    return stream->frame_bytes != 0 ? stream->data_bytes / stream->frame_bytes : 0;
}

void wav_seek_bytes(WavStream *stream, uint32_t offset)
{
    uint32_t inside = offset > stream->data_offset ? offset - stream->data_offset : 0;
    inside = inside < stream->data_bytes ? inside : stream->data_bytes;
    stream->position = inside - inside % stream->frame_bytes;
}

static int32_t sample_at(const uint8_t *bytes, uint32_t width)
{
    if (width == 1) {
        return (int32_t)bytes[0] - 128;
    }
    uint32_t value = 0;
    for (uint32_t index = 0; index < width; index++) {
        value |= (uint32_t)bytes[index] << (8 * index);
    }
    uint32_t sign = 1u << (8 * width - 1);
    return (int32_t)((value ^ sign) - sign);
}

int wav_read_block(WavStream *stream, int32_t *left, int32_t *right, int capacity)
{
    uint32_t frames_left = (stream->data_bytes - stream->position) / stream->frame_bytes;
    uint32_t frames = WAV_INPUT_BYTES / stream->frame_bytes;
    frames = frames < frames_left ? frames : frames_left;
    frames = frames < (uint32_t)capacity ? frames : (uint32_t)capacity;
    if (frames == 0 || !read_at(stream->source, stream->data_offset + stream->position,
                                stream->input, frames * stream->frame_bytes)) {
        return WAV_END;
    }
    uint32_t width = stream->bits / 8u;
    for (uint32_t frame = 0; frame < frames; frame++) {
        const uint8_t *bytes = stream->input + frame * stream->frame_bytes;
        left[frame] = sample_at(bytes, width);
        right[frame] = stream->channels == 2 ? sample_at(bytes + width, width) : left[frame];
    }
    stream->position += frames * stream->frame_bytes;
    return (int)frames;
}
