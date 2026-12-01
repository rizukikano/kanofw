#include "mp4.h"

#include <stddef.h>
#include <string.h>

#define FOURCC(a, b, c, d) \
    ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

enum {
    BOX_MOOV = FOURCC('m', 'o', 'o', 'v'),
    BOX_TRAK = FOURCC('t', 'r', 'a', 'k'),
    BOX_MDIA = FOURCC('m', 'd', 'i', 'a'),
    BOX_MDHD = FOURCC('m', 'd', 'h', 'd'),
    BOX_HDLR = FOURCC('h', 'd', 'l', 'r'),
    BOX_MINF = FOURCC('m', 'i', 'n', 'f'),
    BOX_STBL = FOURCC('s', 't', 'b', 'l'),
    BOX_STSD = FOURCC('s', 't', 's', 'd'),
    BOX_STSZ = FOURCC('s', 't', 's', 'z'),
    BOX_STSC = FOURCC('s', 't', 's', 'c'),
    BOX_STCO = FOURCC('s', 't', 'c', 'o'),
    BOX_CO64 = FOURCC('c', 'o', '6', '4'),
    BOX_ESDS = FOURCC('e', 's', 'd', 's'),
    BOX_WAVE = FOURCC('w', 'a', 'v', 'e'),
    BOX_MP4A = FOURCC('m', 'p', '4', 'a'),
    BOX_ALAC = FOURCC('a', 'l', 'a', 'c'),
    HANDLER_SOUND = FOURCC('s', 'o', 'u', 'n'),
    BOX_HEADER_BYTES = 8,
    BOX_WIDE_HEADER_BYTES = 16,
    BOX_BUDGET = 4096,
    MAX_DEPTH = 10,
    SAMPLE_ENTRY_BYTES = 36,
    SAMPLE_ENTRY_VERSION_OFFSET = 16,
    SAMPLE_ENTRY_CHANNELS_OFFSET = 24,
    SAMPLE_ENTRY_RATE_OFFSET = 32,
    SAMPLE_ENTRY_V1_EXTRA = 16,
    STSD_ENTRY_LIMIT = 8,
    ESDS_BYTES = 192,
    TAG_ES_DESCRIPTOR = 3,
    TAG_DECODER_CONFIG = 4,
    TAG_DECODER_SPECIFIC = 5,
    DECODER_CONFIG_FIXED_BYTES = 13,
    OBJECT_TYPE_AAC = 0x40,
    RUN_ENTRY_BYTES = 12,
    SIZE_ENTRY_BYTES = 4
};

typedef struct Mp4Box {
    uint32_t type;
    uint32_t body;
    uint32_t end;
} Mp4Box;

typedef struct Mp4Scan {
    Mp4Track *track;
    uint32_t budget;
    bool audio;
    bool have_header;
    bool have_sizes;
    bool have_runs;
    bool have_chunks;
    bool done;
} Mp4Scan;

static uint32_t be16(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 8 | bytes[1];
}

static uint32_t be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

static uint32_t min_u32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static bool fetch(const ByteSource *source, uint32_t offset, void *buffer, uint32_t length)
{
    if (offset > source->size || length > source->size - offset) {
        return false;
    }
    return source->read(source->context, offset, buffer, length);
}

static bool read_box(const ByteSource *source, uint32_t offset, uint32_t limit, Mp4Box *box)
{
    uint8_t header[BOX_WIDE_HEADER_BYTES];
    if (limit < offset || limit - offset < BOX_HEADER_BYTES ||
        !fetch(source, offset, header, BOX_HEADER_BYTES)) {
        return false;
    }
    uint32_t available = limit - offset;
    uint32_t size = be32(header);
    uint32_t header_size = BOX_HEADER_BYTES;
    if (size == 1) {
        if (available < BOX_WIDE_HEADER_BYTES ||
            !fetch(source, offset + BOX_HEADER_BYTES, header + BOX_HEADER_BYTES, 8)) {
            return false;
        }
        header_size = BOX_WIDE_HEADER_BYTES;
        size = be32(header + 8) != 0 ? available : be32(header + 12);
    } else if (size == 0) {
        size = available;
    }
    if (size < header_size) {
        return false;
    }
    box->type = be32(header + 4);
    box->body = offset + header_size;
    box->end = offset + min_u32(size, available);
    return box->end >= box->body;
}

static const uint8_t *window_bytes(const ByteSource *source, Mp4Window *window, uint8_t *buffer,
                                   uint32_t capacity, uint32_t offset, uint32_t length,
                                   uint32_t table_end)
{
    bool inside = window->length != 0 && offset >= window->start &&
                  length <= window->length && offset - window->start <= window->length - length;
    if (!inside) {
        if (offset > table_end || table_end - offset < length) {
            return NULL;
        }
        uint32_t want = min_u32(table_end - offset, capacity);
        if (!fetch(source, offset, buffer, want)) {
            window->length = 0;
            return NULL;
        }
        window->start = offset;
        window->length = want;
    }
    return buffer + (offset - window->start);
}

static bool table_end(uint32_t offset, uint32_t count, uint32_t entry_bytes, uint32_t *end)
{
    uint64_t finish = (uint64_t)offset + (uint64_t)count * entry_bytes;
    if (finish > UINT32_MAX) {
        return false;
    }
    *end = (uint32_t)finish;
    return true;
}

static bool sample_size(Mp4Track *track, uint32_t index, uint32_t *size)
{
    if (track->fixed_size != 0) {
        *size = track->fixed_size;
        return true;
    }
    uint32_t end;
    if (index >= track->sample_count ||
        !table_end(track->sizes_offset, track->sample_count, SIZE_ENTRY_BYTES, &end)) {
        return false;
    }
    const uint8_t *entry = window_bytes(track->source, &track->size_window, track->size_bytes,
                                        MP4_SIZE_WINDOW_BYTES,
                                        track->sizes_offset + index * SIZE_ENTRY_BYTES,
                                        SIZE_ENTRY_BYTES, end);
    if (entry == NULL) {
        return false;
    }
    *size = be32(entry);
    return true;
}

static bool chunk_offset(Mp4Track *track, uint32_t chunk, uint32_t *offset)
{
    uint32_t entry_bytes = track->wide_offsets ? 8u : 4u;
    uint32_t end;
    if (chunk >= track->chunk_count ||
        !table_end(track->offsets_offset, track->chunk_count, entry_bytes, &end)) {
        return false;
    }
    const uint8_t *entry = window_bytes(track->source, &track->chunk_window, track->chunk_bytes,
                                        MP4_CHUNK_WINDOW_BYTES,
                                        track->offsets_offset + chunk * entry_bytes, entry_bytes,
                                        end);
    if (entry == NULL) {
        return false;
    }
    if (track->wide_offsets) {
        if (be32(entry) != 0) {
            return false;
        }
        entry += 4;
    }
    *offset = be32(entry);
    return true;
}

static bool run_entry(Mp4Track *track, uint32_t run, uint32_t *first_chunk, uint32_t *per_chunk)
{
    uint32_t end;
    if (run >= track->run_count ||
        !table_end(track->runs_offset, track->run_count, RUN_ENTRY_BYTES, &end)) {
        return false;
    }
    const uint8_t *entry = window_bytes(track->source, &track->run_window, track->run_bytes,
                                        MP4_RUN_WINDOW_BYTES,
                                        track->runs_offset + run * RUN_ENTRY_BYTES,
                                        RUN_ENTRY_BYTES, end);
    if (entry == NULL) {
        return false;
    }
    *first_chunk = be32(entry);
    *per_chunk = be32(entry + 4);
    return true;
}

static bool load_run(Mp4Track *track, uint32_t run, uint32_t *first_chunk, uint32_t *per_chunk)
{
    uint32_t next_first = track->chunk_count + 1;
    if (!run_entry(track, run, first_chunk, per_chunk) || *first_chunk == 0 || *per_chunk == 0 ||
        *first_chunk > track->chunk_count) {
        return false;
    }
    if (run + 1 < track->run_count) {
        uint32_t following_per;
        if (!run_entry(track, run + 1, &next_first, &following_per)) {
            return false;
        }
        if (next_first <= *first_chunk) {
            return false;
        }
        next_first = min_u32(next_first, track->chunk_count + 1);
    }
    track->cursor_run = run;
    track->run_samples = *per_chunk;
    track->next_run_chunk = next_first;
    return true;
}

static bool locate(Mp4Track *track, uint32_t index)
{
    uint64_t base = 0;
    for (uint32_t run = 0; run < track->run_count; run++) {
        uint32_t first;
        uint32_t per_chunk;
        if (!load_run(track, run, &first, &per_chunk) || (run == 0 && first != 1)) {
            return false;
        }
        uint64_t count = (uint64_t)(track->next_run_chunk - first) * per_chunk;
        if (index - base >= count) {
            base += count;
            continue;
        }
        uint32_t within_run = (uint32_t)(index - base);
        uint32_t chunk = first - 1 + within_run / per_chunk;
        uint32_t within = within_run % per_chunk;
        uint32_t offset;
        if (!chunk_offset(track, chunk, &offset)) {
            return false;
        }
        uint64_t position = offset;
        for (uint32_t step = 0; step < within; step++) {
            uint32_t size;
            if (!sample_size(track, index - within + step, &size)) {
                return false;
            }
            position += size;
        }
        if (position > UINT32_MAX) {
            return false;
        }
        track->cursor_index = index;
        track->cursor_offset = (uint32_t)position;
        track->cursor_left = per_chunk - within - 1;
        track->cursor_chunk = chunk;
        return true;
    }
    return false;
}

static bool advance(Mp4Track *track)
{
    uint32_t size;
    if (!sample_size(track, track->cursor_index, &size)) {
        return false;
    }
    if (track->cursor_left > 0) {
        uint64_t position = (uint64_t)track->cursor_offset + size;
        if (position > UINT32_MAX) {
            return false;
        }
        track->cursor_offset = (uint32_t)position;
        track->cursor_left--;
        track->cursor_index++;
        return true;
    }
    uint32_t chunk = track->cursor_chunk + 1;
    if (chunk >= track->chunk_count) {
        return false;
    }
    if (chunk + 1 >= track->next_run_chunk) {
        uint32_t first;
        uint32_t per_chunk;
        if (!load_run(track, track->cursor_run + 1, &first, &per_chunk)) {
            return false;
        }
    }
    uint32_t offset;
    if (!chunk_offset(track, chunk, &offset)) {
        return false;
    }
    track->cursor_offset = offset;
    track->cursor_left = track->run_samples - 1;
    track->cursor_chunk = chunk;
    track->cursor_index++;
    return true;
}

bool mp4_sample(Mp4Track *track, uint32_t index, uint32_t *offset, uint32_t *size)
{
    if (index >= track->sample_count) {
        return false;
    }
    if (!track->cursor_valid || track->cursor_index != index) {
        bool step = track->cursor_valid && track->cursor_index + 1 == index;
        track->cursor_valid = false;
        if (!(step ? advance(track) : locate(track, index))) {
            return false;
        }
        track->cursor_valid = true;
    }
    uint32_t length;
    if (!sample_size(track, index, &length)) {
        return false;
    }
    uint32_t file_size = track->source->size;
    if (track->cursor_offset > file_size || length > file_size - track->cursor_offset) {
        return false;
    }
    *offset = track->cursor_offset;
    *size = length;
    return true;
}

uint32_t mp4_duration_ms(const Mp4Track *track)
{
    if (track->timescale == 0) {
        return 0;
    }
    uint64_t seconds = track->duration / track->timescale;
    if (seconds > UINT32_MAX / 1000u - 1u) {
        return UINT32_MAX;
    }
    uint64_t rest = track->duration % track->timescale;
    return (uint32_t)(seconds * 1000u + rest * 1000u / track->timescale);
}

static bool parse_mdhd(Mp4Scan *scan, const Mp4Box *box)
{
    uint8_t data[32];
    uint32_t length = box->end - box->body;
    if (length < 20 || !fetch(scan->track->source, box->body, data, min_u32(length, sizeof data))) {
        return false;
    }
    if (data[0] == 1) {
        if (length < 32) {
            return false;
        }
        scan->track->timescale = be32(data + 20);
        scan->track->duration = (uint64_t)be32(data + 24) << 32 | be32(data + 28);
    } else {
        scan->track->timescale = be32(data + 12);
        scan->track->duration = be32(data + 16);
    }
    scan->have_header = scan->track->timescale != 0;
    return scan->have_header;
}

static void parse_hdlr(Mp4Scan *scan, const Mp4Box *box)
{
    uint8_t data[12];
    if (box->end - box->body >= sizeof data &&
        fetch(scan->track->source, box->body, data, sizeof data)) {
        scan->audio = be32(data + 8) == HANDLER_SOUND;
    }
}

static void parse_stsz(Mp4Scan *scan, const Mp4Box *box)
{
    uint8_t data[12];
    Mp4Track *track = scan->track;
    uint32_t length = box->end - box->body;
    if (length < sizeof data || !fetch(track->source, box->body, data, sizeof data)) {
        return;
    }
    uint32_t count = be32(data + 8);
    uint32_t fixed = be32(data + 4);
    uint64_t need = fixed == 0 ? (uint64_t)count * SIZE_ENTRY_BYTES : 0;
    if (need > length - sizeof data || count == 0) {
        return;
    }
    track->fixed_size = fixed;
    track->sample_count = count;
    track->sizes_offset = box->body + (uint32_t)sizeof data;
    track->size_window.length = 0;
    scan->have_sizes = true;
}

static void parse_stsc(Mp4Scan *scan, const Mp4Box *box)
{
    uint8_t data[8];
    Mp4Track *track = scan->track;
    uint32_t length = box->end - box->body;
    if (length < sizeof data || !fetch(track->source, box->body, data, sizeof data)) {
        return;
    }
    uint32_t count = be32(data + 4);
    if ((uint64_t)count * RUN_ENTRY_BYTES > length - sizeof data || count == 0) {
        return;
    }
    track->run_count = count;
    track->runs_offset = box->body + (uint32_t)sizeof data;
    track->run_window.length = 0;
    scan->have_runs = true;
}

static void parse_chunk_offsets(Mp4Scan *scan, const Mp4Box *box, bool wide)
{
    uint8_t data[8];
    Mp4Track *track = scan->track;
    uint32_t length = box->end - box->body;
    if (length < sizeof data || !fetch(track->source, box->body, data, sizeof data)) {
        return;
    }
    uint32_t count = be32(data + 4);
    uint32_t entry_bytes = wide ? 8u : 4u;
    if ((uint64_t)count * entry_bytes > length - sizeof data || count == 0) {
        return;
    }
    track->wide_offsets = wide;
    track->chunk_count = count;
    track->offsets_offset = box->body + (uint32_t)sizeof data;
    track->chunk_window.length = 0;
    scan->have_chunks = true;
}

static bool descriptor_header(const uint8_t *bytes, uint32_t length, uint32_t *position,
                              uint8_t *tag, uint32_t *size)
{
    if (*position >= length) {
        return false;
    }
    *tag = bytes[(*position)++];
    uint32_t value = 0;
    for (int step = 0; step < 4; step++) {
        if (*position >= length) {
            return false;
        }
        uint8_t byte = bytes[(*position)++];
        value = value << 7 | (byte & 0x7Fu);
        if ((byte & 0x80) == 0) {
            break;
        }
    }
    *size = min_u32(value, length - *position);
    return true;
}

static void parse_esds(Mp4Scan *scan, const Mp4Box *box)
{
    uint8_t data[ESDS_BYTES];
    Mp4Track *track = scan->track;
    uint32_t length = min_u32(box->end - box->body, sizeof data);
    if (length < 8 || !fetch(track->source, box->body, data, length)) {
        return;
    }
    uint32_t position = 4;
    bool aac = false;
    uint8_t tag;
    uint32_t size;
    while (descriptor_header(data, length, &position, &tag, &size)) {
        if (tag == TAG_ES_DESCRIPTOR) {
            if (size < 3) {
                return;
            }
            uint8_t flags = data[position + 2];
            position += 3;
            if (flags & 0x80) {
                position += 2;
            }
            if (flags & 0x40) {
                position += position < length ? 1u + data[position] : 0u;
            }
            if (flags & 0x20) {
                position += 2;
            }
            if (position > length) {
                return;
            }
        } else if (tag == TAG_DECODER_CONFIG) {
            if (size < DECODER_CONFIG_FIXED_BYTES) {
                return;
            }
            aac = data[position] == OBJECT_TYPE_AAC;
            position += DECODER_CONFIG_FIXED_BYTES;
        } else if (tag == TAG_DECODER_SPECIFIC) {
            if (!aac || size < 2) {
                return;
            }
            track->config_length = (uint8_t)min_u32(size, MP4_CONFIG_MAX);
            memcpy(track->config, data + position, track->config_length);
            track->codec = MP4_CODEC_AAC;
            return;
        } else {
            position += size;
        }
    }
}

static void parse_alac_config(Mp4Scan *scan, const Mp4Box *box)
{
    Mp4Track *track = scan->track;
    uint32_t length = box->end - box->body;
    if (length < 4 + 24) {
        return;
    }
    track->config_length = (uint8_t)min_u32(length - 4, MP4_CONFIG_MAX);
    if (fetch(track->source, box->body + 4, track->config, track->config_length)) {
        track->codec = MP4_CODEC_ALAC;
    }
}

static void visit_entry_children(Mp4Scan *scan, uint32_t entry_type, uint32_t start, uint32_t end,
                                 int depth)
{
    Mp4Box box;
    uint32_t offset = start;
    while (scan->track->codec == MP4_CODEC_NONE && depth < MAX_DEPTH && scan->budget > 0 &&
           read_box(scan->track->source, offset, end, &box)) {
        scan->budget--;
        if (entry_type == BOX_MP4A && box.type == BOX_ESDS) {
            parse_esds(scan, &box);
        } else if (entry_type == BOX_ALAC && box.type == BOX_ALAC) {
            parse_alac_config(scan, &box);
        } else if (box.type == BOX_WAVE) {
            visit_entry_children(scan, entry_type, box.body, box.end, depth + 1);
        }
        offset = box.end;
    }
}

static void parse_sample_entry(Mp4Scan *scan, const Mp4Box *entry, uint32_t start, int depth)
{
    uint8_t data[SAMPLE_ENTRY_BYTES];
    Mp4Track *track = scan->track;
    if (entry->end - start < SAMPLE_ENTRY_BYTES ||
        !fetch(track->source, start, data, SAMPLE_ENTRY_BYTES)) {
        return;
    }
    uint32_t version = be16(data + SAMPLE_ENTRY_VERSION_OFFSET);
    if (version > 1) {
        return;
    }
    track->entry_channels = (uint16_t)be16(data + SAMPLE_ENTRY_CHANNELS_OFFSET);
    track->entry_sample_rate = be16(data + SAMPLE_ENTRY_RATE_OFFSET);
    uint32_t children = start + SAMPLE_ENTRY_BYTES + (version == 1 ? SAMPLE_ENTRY_V1_EXTRA : 0u);
    if (children <= entry->end) {
        visit_entry_children(scan, entry->type, children, entry->end, depth);
    }
}

static void parse_stsd(Mp4Scan *scan, const Mp4Box *box, int depth)
{
    uint8_t data[8];
    if (box->end - box->body < sizeof data ||
        !fetch(scan->track->source, box->body, data, sizeof data)) {
        return;
    }
    uint32_t count = min_u32(be32(data + 4), STSD_ENTRY_LIMIT);
    uint32_t offset = box->body + (uint32_t)sizeof data;
    Mp4Box entry;
    for (uint32_t index = 0; index < count && scan->track->codec == MP4_CODEC_NONE &&
                             read_box(scan->track->source, offset, box->end, &entry);
         index++) {
        if (entry.type == BOX_MP4A || entry.type == BOX_ALAC) {
            parse_sample_entry(scan, &entry, offset, depth);
        }
        offset = entry.end;
    }
}

static void begin_track(Mp4Scan *scan)
{
    const ByteSource *source = scan->track->source;
    memset(scan->track, 0, sizeof *scan->track);
    scan->track->source = source;
    scan->audio = false;
    scan->have_header = false;
    scan->have_sizes = false;
    scan->have_runs = false;
    scan->have_chunks = false;
}

static bool track_usable(const Mp4Scan *scan)
{
    return scan->audio && scan->have_header && scan->have_sizes && scan->have_runs &&
           scan->have_chunks && scan->track->codec != MP4_CODEC_NONE;
}

static void visit_boxes(Mp4Scan *scan, uint32_t start, uint32_t end, int depth)
{
    Mp4Box box;
    uint32_t offset = start;
    while (!scan->done && scan->budget > 0 && depth < MAX_DEPTH &&
           read_box(scan->track->source, offset, end, &box)) {
        scan->budget--;
        switch (box.type) {
        case BOX_MOOV:
        case BOX_MDIA:
        case BOX_MINF:
        case BOX_STBL:
            visit_boxes(scan, box.body, box.end, depth + 1);
            break;
        case BOX_TRAK:
            begin_track(scan);
            visit_boxes(scan, box.body, box.end, depth + 1);
            scan->done = track_usable(scan);
            break;
        case BOX_MDHD:
            parse_mdhd(scan, &box);
            break;
        case BOX_HDLR:
            parse_hdlr(scan, &box);
            break;
        case BOX_STSD:
            parse_stsd(scan, &box, depth + 1);
            break;
        case BOX_STSZ:
            parse_stsz(scan, &box);
            break;
        case BOX_STSC:
            parse_stsc(scan, &box);
            break;
        case BOX_STCO:
            parse_chunk_offsets(scan, &box, false);
            break;
        case BOX_CO64:
            parse_chunk_offsets(scan, &box, true);
            break;
        default:
            break;
        }
        offset = box.end;
    }
}

bool mp4_open(Mp4Track *track, const ByteSource *source)
{
    Mp4Scan scan;
    memset(&scan, 0, sizeof scan);
    memset(track, 0, sizeof *track);
    track->source = source;
    scan.track = track;
    scan.budget = BOX_BUDGET;
    visit_boxes(&scan, 0, source->size, 0);
    if (!scan.done) {
        memset(track, 0, sizeof *track);
        track->source = source;
    }
    return scan.done;
}
