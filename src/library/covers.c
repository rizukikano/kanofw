#include "covers.h"

#include <stddef.h>
#include <string.h>

#include "jpeg.h"
#include "png.h"
#include "library.h"
#include "library_view.h"
#include "tags.h"

enum {
    LARGE_SIDE = 160,
    SMALL_SIDE = 104,
    SMALL_SLOTS = 7,
    LARGE_PIXELS = LARGE_SIDE * LARGE_SIDE,
    SMALL_PIXELS = SMALL_SIDE * SMALL_SIDE,
    PENDING_MAX = 8,
    NO_ALBUM = -1
};

typedef struct Slot {
    int album;
    int side;
    uint32_t used;
    uint16_t *pixels;
} Slot;

typedef struct Request {
    int16_t album;
    bool large;
} Request;

static uint16_t *pixel_memory;
static Slot large_slot;
static Slot small_slots[SMALL_SLOTS];
static Request pending[PENDING_MAX];
static int pending_count;
static uint8_t missing[INDEX_MAX_ALBUMS / 8];
static uint32_t epoch;
static FatEntry file;
static TrackTags tags;

static uint32_t decoder_scratch_bytes(void)
{
    uint32_t png = png_memory_needed();
    uint32_t jpeg = jpeg_scratch_needed();
    return ((png > jpeg ? png : jpeg) + 7u) & ~7u;
}

uint32_t covers_memory_needed(void)
{
    return (LARGE_PIXELS + SMALL_SLOTS * SMALL_PIXELS) * sizeof(uint16_t) + decoder_scratch_bytes();
}

void covers_set_memory(void *memory, uint32_t bytes)
{
    pixel_memory = bytes >= covers_memory_needed() ? memory : NULL;
    uint32_t pixel_bytes = (LARGE_PIXELS + SMALL_SLOTS * SMALL_PIXELS) * (uint32_t)sizeof(uint16_t);
    uint8_t *decoder_scratch = pixel_memory != NULL ? (uint8_t *)memory + pixel_bytes : NULL;
    uint32_t scratch_bytes = pixel_memory != NULL ? decoder_scratch_bytes() : 0;
    png_set_memory(decoder_scratch, scratch_bytes);
    jpeg_set_scratch(decoder_scratch, scratch_bytes);
    covers_reset();
}

void covers_reset(void)
{
    large_slot = (Slot){NO_ALBUM, 0, 0, pixel_memory};
    for (int index = 0; index < SMALL_SLOTS; index++) {
        uint16_t *pixels = pixel_memory != NULL ? pixel_memory + LARGE_PIXELS + index * SMALL_PIXELS
                                                : NULL;
        small_slots[index] = (Slot){NO_ALBUM, 0, 0, pixels};
    }
    pending_count = 0;
    epoch = 2;
    memset(missing, 0, sizeof missing);
}

void covers_frame_done(void)
{
    epoch++;
}

bool covers_wanted(void)
{
    return pending_count > 0;
}

static Slot *find_small(int album)
{
    for (int index = 0; index < SMALL_SLOTS; index++) {
        if (small_slots[index].album == album) {
            return &small_slots[index];
        }
    }
    return NULL;
}

static void request(int album, bool large)
{
    for (int index = 0; index < pending_count; index++) {
        if (pending[index].album == album && pending[index].large == large) {
            return;
        }
    }
    if (pending_count == PENDING_MAX) {
        memmove(pending, pending + 1, (PENDING_MAX - 1) * sizeof pending[0]);
        pending_count--;
    }
    pending[pending_count++] = (Request){(int16_t)album, large};
}

static bool known_missing(int album)
{
    return (missing[album / 8] >> (album % 8) & 1u) != 0;
}

bool library_cover(int album, bool large, Cover *cover)
{
    if (album < 0 || album >= INDEX_MAX_ALBUMS || large_slot.pixels == NULL) {
        return false;
    }
    Slot *exact = large ? (large_slot.album == album ? &large_slot : NULL) : find_small(album);
    Slot *other = large ? find_small(album) : (large_slot.album == album ? &large_slot : NULL);
    if (exact == NULL && !known_missing(album)) {
        request(album, large);
    }
    Slot *slot = exact != NULL ? exact : other;
    if (slot == NULL) {
        return false;
    }
    slot->used = epoch;
    *cover = (Cover){slot->pixels, slot->side};
    return true;
}

static Slot *slot_for(bool large)
{
    if (large) {
        return &large_slot;
    }
    Slot *choice = NULL;
    for (int index = 0; index < SMALL_SLOTS; index++) {
        Slot *slot = &small_slots[index];
        if (slot->album == NO_ALBUM) {
            return slot;
        }
        if (slot->used + 1 < epoch && (choice == NULL || slot->used < choice->used)) {
            choice = slot;
        }
    }
    return choice;
}

static bool read_file(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    (void)context;
    return fat_read(library_view_fat(), &file, offset, buffer, length) == length;
}

static JpegResult decode_picture(const ByteSource *source, uint32_t offset, uint32_t length,
                                 JpegOutput *output)
{
    if (!png_has_signature(source, offset, length)) {
        return jpeg_decode_square(source, offset, length, output);
    }
    uint32_t spare_bytes;
    uint8_t *spare = library_view_spare(&spare_bytes);
    return png_decode_square(source, offset, length, output, spare, spare_bytes);
}

static JpegResult decode(int album, Slot *slot, bool (*keep_going)(void *context), void *context)
{
    const LibraryIndex *index = library_view_index();
    const IndexTrack *track = &index->tracks[index->albums[album].first_track];
    file = (FatEntry){.size = track->size, .first_cluster = track->first_cluster,
                      .contiguous = track->contiguous != 0};
    ByteSource source = {read_file, NULL, file.size};
    JpegOutput output = {slot->pixels, slot == &large_slot ? LARGE_SIDE : SMALL_SIDE, 0, keep_going,
                         context};
    JpegResult result = JPEG_UNSUPPORTED;
    if (tags_read(&source, &tags) && tags.picture_size != 0) {
        result = decode_picture(&source, tags.picture_offset, tags.picture_size, &output);
    }
    const IndexAlbum *entry = &index->albums[album];
    if (result != JPEG_OK && result != JPEG_ABORTED && entry->cover_size != 0) {
        file = (FatEntry){.size = entry->cover_size, .first_cluster = entry->cover_cluster};
        fat_detect_contiguous(library_view_fat(), &file);
        ByteSource image = {read_file, NULL, file.size};
        output.side = 0;
        result = decode_picture(&image, 0, file.size, &output);
    }
    slot->side = output.side;
    return result;
}

bool covers_service(bool (*keep_going)(void *context), void *context)
{
    const LibraryIndex *index = library_view_index();
    if (pending_count == 0 || index == NULL || pixel_memory == NULL) {
        return false;
    }
    Request wanted = pending[pending_count - 1];
    Slot *slot = slot_for(wanted.large);
    if (slot == NULL || wanted.album >= index->album_count || known_missing(wanted.album)) {
        pending_count--;
        return false;
    }
    slot->album = NO_ALBUM;
    JpegResult result = decode(wanted.album, slot, keep_going, context);
    if (result == JPEG_ABORTED) {
        return false;
    }
    pending_count--;
    if (result != JPEG_OK || slot->side == 0) {
        missing[wanted.album / 8] |= (uint8_t)(1u << (wanted.album % 8));
        return false;
    }
    slot->album = wanted.album;
    slot->used = epoch;
    return true;
}

static bool is_png(void)
{
    uint8_t magic[4];
    ByteSource source = {read_file, NULL, file.size};
    return source.read(NULL, tags.picture_offset, magic, 4) && magic[0] == 0x89 &&
           magic[1] == 'P' && magic[2] == 'N' && magic[3] == 'G';
}

CoverSurvey covers_survey(int limit)
{
    CoverSurvey survey = {0};
    const LibraryIndex *index = library_view_index();
    if (index == NULL || pixel_memory == NULL) {
        return survey;
    }
    Slot scratch = {NO_ALBUM, 0, 0, small_slots[0].pixels};
    for (int album = 0; album < index->album_count && album < limit; album++) {
        survey.checked++;
        JpegResult result = decode(album, &scratch, NULL, NULL);
        if (result == JPEG_OK && scratch.side > 0) {
            survey.decoded++;
        } else if (tags.picture_size == 0) {
            survey.none++;
        } else if (is_png()) {
            survey.png++;
        } else if (result == JPEG_UNSUPPORTED) {
            survey.progressive++;
        } else {
            survey.other++;
        }
    }
    return survey;
}
