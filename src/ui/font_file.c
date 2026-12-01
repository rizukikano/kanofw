#include "font_file.h"

#include <stddef.h>

#include "gfx.h"

enum {
    HEADER_BYTES = 16,
    MAX_RANGES = 16,
    MAX_CELL = 16,
    MAX_RECORD = 1 + MAX_CELL * MAX_CELL / 2,
    CACHE_SLOTS = 192,
    EMPTY_SLOT = 0
};

typedef struct Range {
    uint32_t first;
    uint32_t count;
    uint32_t index;
} Range;

typedef struct Slot {
    uint32_t codepoint;
    uint32_t used_at;
    uint8_t record[MAX_RECORD];
} Slot;

static FontFileRead file_read;
static void *file_context;
static Range ranges[MAX_RANGES];
static uint32_t range_count;
static uint32_t glyphs_offset;
static uint32_t record_size;
static uint8_t cell_width;
static uint8_t cell_height;
static uint8_t baseline;
static uint32_t clock;
static Slot slots[CACHE_SLOTS];

static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 |
           (uint32_t)bytes[3] << 24;
}

static bool glyph_index(uint32_t codepoint, uint32_t *index)
{
    for (uint32_t position = 0; position < range_count; position++) {
        const Range *range = &ranges[position];
        if (codepoint >= range->first && codepoint - range->first < range->count) {
            *index = range->index + codepoint - range->first;
            return true;
        }
    }
    return false;
}

static Slot *cached(uint32_t codepoint)
{
    for (int position = 0; position < CACHE_SLOTS; position++) {
        if (slots[position].codepoint == codepoint) {
            return &slots[position];
        }
    }
    return NULL;
}

static Slot *oldest(void)
{
    Slot *choice = &slots[0];
    for (int position = 1; position < CACHE_SLOTS; position++) {
        if (clock - slots[position].used_at > clock - choice->used_at) {
            choice = &slots[position];
        }
    }
    return choice;
}

static Slot *load(uint32_t codepoint, uint32_t index)
{
    Slot *slot = oldest();
    slot->codepoint = EMPTY_SLOT;
    if (!file_read(file_context, glyphs_offset + index * record_size, slot->record, record_size)) {
        return NULL;
    }
    slot->codepoint = codepoint;
    return slot;
}

static bool lookup(void *context, uint32_t codepoint, GfxExtraGlyph *glyph)
{
    (void)context;
    uint32_t index;
    if (!glyph_index(codepoint, &index)) {
        return false;
    }
    Slot *slot = cached(codepoint);
    if (slot == NULL) {
        slot = load(codepoint, index);
    }
    if (slot == NULL || slot->record[0] == 0) {
        return false;
    }
    slot->used_at = ++clock;
    *glyph = (GfxExtraGlyph){slot->record + 1, cell_width, cell_height, slot->record[0], baseline};
    return true;
}

static bool read_ranges(uint32_t count, uint32_t glyph_total, uint32_t size)
{
    uint32_t index = 0;
    for (uint32_t position = 0; position < count; position++) {
        uint8_t raw[8];
        if (!file_read(file_context, HEADER_BYTES + 8 * position, raw, sizeof raw)) {
            return false;
        }
        ranges[position] = (Range){le32(raw), le32(raw + 4), index};
        if (ranges[position].first == EMPTY_SLOT || ranges[position].count > glyph_total - index) {
            return false;
        }
        index += ranges[position].count;
    }
    glyphs_offset = HEADER_BYTES + 8 * count;
    return index == glyph_total && glyph_total <= (size - glyphs_offset) / record_size;
}

bool font_file_open(FontFileRead read, void *context, uint32_t size)
{
    uint8_t header[HEADER_BYTES];
    gfx_set_glyph_source(NULL, NULL);
    file_read = read;
    file_context = context;
    range_count = 0;
    if (size < HEADER_BYTES || !read(context, 0, header, sizeof header) || header[0] != 'N' ||
        header[1] != 'E' || header[2] != 'O' || header[3] != 'F' || header[4] != 1) {
        return false;
    }
    cell_width = header[5];
    cell_height = header[6];
    baseline = header[7];
    uint32_t count = le32(header + 8);
    if (cell_width == 0 || cell_width > MAX_CELL || cell_height == 0 || cell_height > MAX_CELL ||
        count == 0 || count > MAX_RANGES || size < HEADER_BYTES + 8 * count) {
        return false;
    }
    record_size = 1 + (cell_width * cell_height + 1) / 2;
    for (int position = 0; position < CACHE_SLOTS; position++) {
        slots[position].codepoint = EMPTY_SLOT;
    }
    if (!read_ranges(count, le32(header + 12), size)) {
        return false;
    }
    range_count = count;
    gfx_set_glyph_source(lookup, NULL);
    return true;
}
