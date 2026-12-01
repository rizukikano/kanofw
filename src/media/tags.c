#include "tags.h"

#include <stddef.h>
#include <string.h>

#include "text.h"

enum {
    FIELD_BUFFER = 512,
    ID3_HEADER = 10,
    ID3_FOOTER_FLAG = 0x10,
    ID3_EXTENDED_FLAG = 0x40,
    ID3V1_SIZE = 128,
    FLAC_STREAMINFO = 0,
    FLAC_VORBIS_COMMENT = 4,
    FLAC_PICTURE = 6,
    PICTURE_FRONT_COVER = 3,
    MP3_SYNC_SEARCH = 65536,
    MP3_SCAN_CHUNK = 256,
    GENRE_TABLE_SIZE = 80,
    MP4_MAX_DEPTH = 8,
    MP4_BOX_LIMIT = 1024,
    MP4A_CHILDREN = 44,
    MP4_DATA_UTF8 = 1,
    MP4_DATA_JPEG = 13,
    MP4_DATA_PNG = 14,
    ES_DESCRIPTOR_TAG = 3,
    DECODER_CONFIG_TAG = 4,
    DECODER_SPECIFIC_TAG = 5,
    DECODER_CONFIG_SIZE = 13,
    ES_DEPENDS_FLAG = 0x80,
    ES_URL_FLAG = 0x40,
    ES_OCR_FLAG = 0x20,
    AAC_OBJECT_LC = 2,
    AAC_OBJECT_ESCAPE = 31,
    AAC_EXPLICIT_RATE = 15,
    AAC_RATE_COUNT = 13,
    ALAC_CONFIG_SIZE = 24,
    ALAC_MAX_FRAME = 4096
};

typedef struct Reader {
    const ByteSource *source;
    uint8_t buffer[FIELD_BUFFER];
} Reader;

typedef enum Field {
    FIELD_NONE,
    FIELD_TITLE,
    FIELD_ARTIST,
    FIELD_ALBUM,
    FIELD_ALBUM_ARTIST,
    FIELD_TRACK,
    FIELD_DISC,
    FIELD_YEAR,
    FIELD_GENRE,
    FIELD_GAIN_TRACK,
    FIELD_GAIN_ALBUM
} Field;

static const char *const ID3V1_GENRES[GENRE_TABLE_SIZE] = {
    "Blues", "Classic Rock", "Country", "Dance", "Disco", "Funk", "Grunge", "Hip-Hop", "Jazz",
    "Metal", "New Age", "Oldies", "Other", "Pop", "R&B", "Rap", "Reggae", "Rock", "Techno",
    "Industrial", "Alternative", "Ska", "Death Metal", "Pranks", "Soundtrack", "Euro-Techno",
    "Ambient", "Trip-Hop", "Vocal", "Jazz+Funk", "Fusion", "Trance", "Classical", "Instrumental",
    "Acid", "House", "Game", "Sound Clip", "Gospel", "Noise", "Alternative Rock", "Bass", "Soul",
    "Punk", "Space", "Meditative", "Instrumental Pop", "Instrumental Rock", "Ethnic", "Gothic",
    "Darkwave", "Techno-Industrial", "Electronic", "Pop-Folk", "Eurodance", "Dream",
    "Southern Rock", "Comedy", "Cult", "Gangsta", "Top 40", "Christian Rap", "Pop/Funk",
    "Jungle", "Native American", "Cabaret", "New Wave", "Psychedelic", "Rave", "Showtunes",
    "Trailer", "Lo-Fi", "Tribal", "Acid Punk", "Acid Jazz", "Polka", "Retro", "Musical",
    "Rock & Roll", "Hard Rock",
};

static bool read_at(const Reader *reader, uint32_t offset, void *buffer, uint32_t length)
{
    const ByteSource *source = reader->source;
    if (offset > source->size || length > source->size - offset) {
        return false;
    }
    return source->read(source->context, offset, buffer, length);
}

static uint32_t be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

static uint32_t be24(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 16 | (uint32_t)bytes[1] << 8 | bytes[2];
}

static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[3] << 24 | (uint32_t)bytes[2] << 16 | (uint32_t)bytes[1] << 8 | bytes[0];
}

static uint16_t le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[1] << 8 | bytes[0]);
}

static uint32_t syncsafe(const uint8_t *bytes)
{
    return (uint32_t)(bytes[0] & 0x7F) << 21 | (uint32_t)(bytes[1] & 0x7F) << 14 |
           (uint32_t)(bytes[2] & 0x7F) << 7 | (bytes[3] & 0x7F);
}

static bool same(const uint8_t *bytes, const char *text, size_t length)
{
    for (size_t index = 0; index < length; index++) {
        if (bytes[index] != (uint8_t)text[index]) {
            return false;
        }
    }
    return true;
}

static char *field_target(TrackTags *tags, Field field, uint32_t *capacity)
{
    switch (field) {
    case FIELD_TITLE:
        *capacity = TAG_TITLE_MAX;
        return tags->title;
    case FIELD_ARTIST:
        *capacity = TAG_NAME_MAX;
        return tags->artist;
    case FIELD_ALBUM:
        *capacity = TAG_NAME_MAX;
        return tags->album;
    case FIELD_ALBUM_ARTIST:
        *capacity = TAG_NAME_MAX;
        return tags->album_artist;
    case FIELD_GENRE:
        *capacity = TAG_GENRE_MAX;
        return tags->genre;
    default:
        return NULL;
    }
}

static void copy_ascii(char *out, uint32_t capacity, const char *text)
{
    uint32_t index = 0;
    for (; index + 1 < capacity && text[index] != '\0'; index++) {
        out[index] = text[index];
    }
    out[index] = '\0';
}

static void resolve_genre(TrackTags *tags)
{
    const char *text = tags->genre;
    if (text[0] != '(' && (text[0] < '0' || text[0] > '9')) {
        return;
    }
    int number = text_leading_number(text);
    if (number >= 0 && number < GENRE_TABLE_SIZE) {
        copy_ascii(tags->genre, TAG_GENRE_MAX, ID3V1_GENRES[number]);
    }
}

static void store_gain(TrackTags *tags, Field field, const char *text)
{
    const char *cursor = text;
    while (*cursor == ' ') {
        cursor++;
    }
    bool negative = *cursor == '-';
    cursor += (*cursor == '-' || *cursor == '+') ? 1 : 0;
    if (*cursor < '0' || *cursor > '9') {
        return;
    }
    int whole = 0;
    for (; *cursor >= '0' && *cursor <= '9'; cursor++) {
        whole = whole < 100 ? whole * 10 + (*cursor - '0') : whole;
    }
    int hundredths = 0;
    if (*cursor == '.') {
        cursor++;
        for (int digit = 0; digit < 2; digit++) {
            int next = *cursor >= '0' && *cursor <= '9' ? *cursor++ - '0' : 0;
            hundredths = hundredths * 10 + next;
        }
    }
    int value = whole * 100 + hundredths;
    int16_t centibels = (int16_t)(negative ? -value : value);
    if (field == FIELD_GAIN_TRACK) {
        tags->gain_track_cb = centibels;
        tags->gain_flags |= TAG_GAIN_TRACK;
    } else {
        tags->gain_album_cb = centibels;
        tags->gain_flags |= TAG_GAIN_ALBUM;
    }
}

static void store_number(TrackTags *tags, Field field, const char *text)
{
    if (field == FIELD_GAIN_TRACK || field == FIELD_GAIN_ALBUM) {
        store_gain(tags, field, text);
        return;
    }
    int value = text_leading_number(text);
    if (value < 0) {
        return;
    }
    if (field == FIELD_TRACK && value < 256) {
        tags->track = (uint8_t)value;
    } else if (field == FIELD_DISC && value < 256) {
        tags->disc = (uint8_t)value;
    } else if (field == FIELD_YEAR && value >= 1000 && value <= 9999) {
        tags->year = (uint16_t)value;
    }
}

static void store_field(TrackTags *tags, Field field, const uint8_t *data, uint32_t length,
                        TextEncoding encoding)
{
    uint32_t capacity = 0;
    char *target = field_target(tags, field, &capacity);
    if (target != NULL) {
        if (target[0] == '\0') {
            text_to_utf8(target, capacity, data, length, encoding);
        }
        return;
    }
    char number[24];
    text_to_utf8(number, sizeof number, data, length, encoding);
    store_number(tags, field, number);
}

static void note_picture(TrackTags *tags, uint32_t offset, uint32_t size, uint32_t type)
{
    if (size == 0 || tags->picture_is_front) {
        return;
    }
    bool front = type == PICTURE_FRONT_COVER;
    if (tags->picture_size == 0 || front) {
        tags->picture_offset = offset;
        tags->picture_size = size;
        tags->picture_is_front = front;
    }
}

static uint32_t min_u32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static Field vorbis_field(const uint8_t *key, uint32_t length)
{
    static const struct {
        const char *name;
        Field field;
    } KEYS[] = {
        {"TITLE", FIELD_TITLE},       {"ARTIST", FIELD_ARTIST},
        {"ALBUM", FIELD_ALBUM},       {"ALBUMARTIST", FIELD_ALBUM_ARTIST},
        {"ALBUM ARTIST", FIELD_ALBUM_ARTIST},
        {"TRACKNUMBER", FIELD_TRACK}, {"DISCNUMBER", FIELD_DISC},
        {"DATE", FIELD_YEAR},         {"YEAR", FIELD_YEAR},
        {"GENRE", FIELD_GENRE},
        {"REPLAYGAIN_TRACK_GAIN", FIELD_GAIN_TRACK},
        {"REPLAYGAIN_ALBUM_GAIN", FIELD_GAIN_ALBUM},
    };
    for (size_t index = 0; index < sizeof KEYS / sizeof KEYS[0]; index++) {
        if (text_key_equals(key, length, KEYS[index].name)) {
            return KEYS[index].field;
        }
    }
    return FIELD_NONE;
}

static void read_vorbis_comment(Reader *reader, uint32_t offset, uint32_t length, TrackTags *tags)
{
    uint32_t take = min_u32(length, FIELD_BUFFER);
    if (!read_at(reader, offset, reader->buffer, take)) {
        return;
    }
    uint32_t equals = 0;
    while (equals < take && reader->buffer[equals] != '=') {
        equals++;
    }
    Field field = equals < take ? vorbis_field(reader->buffer, equals) : FIELD_NONE;
    if (field != FIELD_NONE) {
        store_field(tags, field, reader->buffer + equals + 1, take - equals - 1, TEXT_UTF8);
    }
}

static void read_vorbis_comments(Reader *reader, uint32_t offset, uint32_t end, TrackTags *tags)
{
    uint8_t word[4];
    if (!read_at(reader, offset, word, 4) || le32(word) > end - offset - 4) {
        return;
    }
    offset += 4 + le32(word);
    if (end - offset < 4 || !read_at(reader, offset, word, 4)) {
        return;
    }
    uint32_t count = le32(word);
    offset += 4;
    for (uint32_t index = 0; index < count && end - offset >= 4; index++) {
        if (!read_at(reader, offset, word, 4)) {
            return;
        }
        uint32_t length = le32(word);
        offset += 4;
        if (length > end - offset) {
            return;
        }
        read_vorbis_comment(reader, offset, length, tags);
        offset += length;
    }
}

static bool skip_counted(Reader *reader, uint32_t *offset, uint32_t end)
{
    uint8_t word[4];
    if (end - *offset < 4 || !read_at(reader, *offset, word, 4) || be32(word) > end - *offset - 4) {
        return false;
    }
    *offset += 4 + be32(word);
    return true;
}

static void read_flac_picture(Reader *reader, uint32_t offset, uint32_t end, TrackTags *tags)
{
    uint8_t word[4];
    if (end - offset < 4 || !read_at(reader, offset, word, 4)) {
        return;
    }
    uint32_t type = be32(word);
    offset += 4;
    if (!skip_counted(reader, &offset, end) || !skip_counted(reader, &offset, end) ||
        end - offset < 20) {
        return;
    }
    offset += 16;
    if (!read_at(reader, offset, word, 4) || be32(word) > end - offset - 4) {
        return;
    }
    note_picture(tags, offset + 4, be32(word), type);
}

static void read_streaminfo(Reader *reader, uint32_t offset, TrackTags *tags)
{
    uint8_t info[18];
    if (!read_at(reader, offset, info, sizeof info)) {
        return;
    }
    tags->sample_rate = (uint32_t)info[10] << 12 | (uint32_t)info[11] << 4 | info[12] >> 4;
    tags->channels = (uint8_t)(((info[12] >> 1) & 7) + 1);
    tags->bits = (uint8_t)((((info[12] & 1) << 4) | info[13] >> 4) + 1);
    uint64_t samples = (uint64_t)(info[13] & 0xF) << 32 | be32(info + 14);
    if (tags->sample_rate != 0) {
        tags->duration_ms = (uint32_t)(samples * 1000 / tags->sample_rate);
    }
}

static bool parse_flac(Reader *reader, uint32_t offset, TrackTags *tags)
{
    uint32_t size = reader->source->size;
    offset += 4;
    for (bool last = false; !last && size - offset >= 4;) {
        uint8_t header[4];
        if (!read_at(reader, offset, header, 4)) {
            break;
        }
        last = (header[0] & 0x80) != 0;
        uint32_t type = header[0] & 0x7F;
        uint32_t length = be24(header + 1);
        offset += 4;
        if (length > size - offset) {
            break;
        }
        if (type == FLAC_STREAMINFO) {
            read_streaminfo(reader, offset, tags);
        } else if (type == FLAC_VORBIS_COMMENT) {
            read_vorbis_comments(reader, offset, offset + length, tags);
        } else if (type == FLAC_PICTURE) {
            read_flac_picture(reader, offset, offset + length, tags);
        }
        offset += length;
    }
    tags->format = MEDIA_FLAC;
    return true;
}

static Field id3_field(const uint8_t *id, bool short_ids)
{
    static const char *const LONG_IDS[] = {"TIT2", "TPE1", "TALB", "TPE2", "TRCK",
                                           "TPOS", "TYER", "TDRC", "TCON"};
    static const char *const SHORT_IDS[] = {"TT2", "TP1", "TAL", "TP2", "TRK",
                                            "TPA", "TYE", "TYE", "TCO"};
    static const Field FIELDS[] = {FIELD_TITLE, FIELD_ARTIST, FIELD_ALBUM,
                                   FIELD_ALBUM_ARTIST, FIELD_TRACK, FIELD_DISC,
                                   FIELD_YEAR, FIELD_YEAR, FIELD_GENRE};
    for (size_t index = 0; index < sizeof FIELDS / sizeof FIELDS[0]; index++) {
        const char *name = short_ids ? SHORT_IDS[index] : LONG_IDS[index];
        if (same(id, name, short_ids ? 3 : 4)) {
            return FIELDS[index];
        }
    }
    return FIELD_NONE;
}

static TextEncoding id3_encoding(uint8_t value)
{
    return value <= TEXT_UTF8 ? (TextEncoding)value : TEXT_LATIN1;
}

static void read_id3_text(Reader *reader, TrackTags *tags, Field field, uint32_t offset,
                          uint32_t size)
{
    uint32_t take = min_u32(size, FIELD_BUFFER);
    if (take < 2 || !read_at(reader, offset, reader->buffer, take)) {
        return;
    }
    store_field(tags, field, reader->buffer + 1, take - 1, id3_encoding(reader->buffer[0]));
}

static void read_id3_picture(Reader *reader, TrackTags *tags, uint32_t offset, uint32_t size,
                             bool short_ids)
{
    uint32_t take = min_u32(size, FIELD_BUFFER);
    if (take < 4 || !read_at(reader, offset, reader->buffer, take)) {
        return;
    }
    const uint8_t *data = reader->buffer;
    TextEncoding encoding = id3_encoding(data[0]);
    uint32_t position = short_ids ? 4 : 1 + text_terminator_end(data + 1, take - 1, TEXT_LATIN1);
    if (position >= take) {
        return;
    }
    uint32_t type = data[position++];
    position += text_terminator_end(data + position, take - position, encoding);
    if (position < size) {
        note_picture(tags, offset + position, size - position, type);
    }
}

static uint32_t frame_size(const uint8_t *header, uint8_t version)
{
    if (version == 2) {
        return be24(header + 3);
    }
    return version == 4 ? syncsafe(header + 4) : be32(header + 4);
}

static uint32_t id3_frames_start(Reader *reader, uint8_t version, uint8_t flags)
{
    uint8_t word[4];
    if ((flags & ID3_EXTENDED_FLAG) == 0 || version < 3 ||
        !read_at(reader, ID3_HEADER, word, 4)) {
        return ID3_HEADER;
    }
    return ID3_HEADER + (version == 3 ? 4 + be32(word) : syncsafe(word));
}

static void read_id3_gain(Reader *reader, TrackTags *tags, uint32_t offset, uint32_t size)
{
    uint32_t take = min_u32(size, FIELD_BUFFER);
    if (take < 3 || !read_at(reader, offset, reader->buffer, take)) {
        return;
    }
    TextEncoding encoding = id3_encoding(reader->buffer[0]);
    char key[32];
    uint32_t value = 1 + text_terminator_end(reader->buffer + 1, take - 1, encoding);
    if (value >= take) {
        return;
    }
    text_to_utf8(key, sizeof key, reader->buffer + 1, value - 1, encoding);
    uint32_t length = (uint32_t)strlen(key);
    Field field = FIELD_NONE;
    if (text_key_equals((const uint8_t *)key, length, "REPLAYGAIN_TRACK_GAIN")) {
        field = FIELD_GAIN_TRACK;
    } else if (text_key_equals((const uint8_t *)key, length, "REPLAYGAIN_ALBUM_GAIN")) {
        field = FIELD_GAIN_ALBUM;
    }
    if (field != FIELD_NONE) {
        store_field(tags, field, reader->buffer + value, take - value, encoding);
    }
}

static void read_id3_frame(Reader *reader, TrackTags *tags, const uint8_t *header,
                           uint32_t data, uint32_t size, bool short_ids)
{
    if (short_ids ? same(header, "PIC", 3) : same(header, "APIC", 4)) {
        read_id3_picture(reader, tags, data, size, short_ids);
        return;
    }
    if (!short_ids && same(header, "TXXX", 4)) {
        read_id3_gain(reader, tags, data, size);
        return;
    }
    Field field = id3_field(header, short_ids);
    if (field != FIELD_NONE) {
        read_id3_text(reader, tags, field, data, size);
    }
}

static uint32_t parse_id3v2(Reader *reader, TrackTags *tags)
{
    uint8_t header[ID3_HEADER];
    if (!read_at(reader, 0, header, ID3_HEADER) || !same(header, "ID3", 3)) {
        return 0;
    }
    uint8_t version = header[3];
    uint32_t tag_end = ID3_HEADER + syncsafe(header + 6);
    uint32_t audio = tag_end + ((header[5] & ID3_FOOTER_FLAG) != 0 ? ID3_HEADER : 0);
    audio = min_u32(audio, reader->source->size);
    tag_end = min_u32(tag_end, reader->source->size);
    if (version < 2 || version > 4) {
        return audio;
    }
    bool short_ids = version == 2;
    uint32_t header_size = short_ids ? 6 : 10;
    uint32_t offset = id3_frames_start(reader, version, header[5]);
    while (offset < tag_end && tag_end - offset >= header_size) {
        uint8_t frame[10];
        if (!read_at(reader, offset, frame, header_size) || frame[0] == 0) {
            break;
        }
        uint32_t data = offset + header_size;
        uint32_t size = frame_size(frame, version);
        if (size > tag_end - data) {
            break;
        }
        read_id3_frame(reader, tags, frame, data, size, short_ids);
        offset = data + size;
    }
    return audio;
}

static void parse_id3v1(Reader *reader, TrackTags *tags)
{
    uint32_t size = reader->source->size;
    uint8_t *tag = reader->buffer;
    if (size < ID3V1_SIZE || !read_at(reader, size - ID3V1_SIZE, tag, ID3V1_SIZE) ||
        !same(tag, "TAG", 3)) {
        return;
    }
    store_field(tags, FIELD_TITLE, tag + 3, 30, TEXT_LATIN1);
    store_field(tags, FIELD_ARTIST, tag + 33, 30, TEXT_LATIN1);
    store_field(tags, FIELD_ALBUM, tag + 63, 30, TEXT_LATIN1);
    if (tags->year == 0) {
        store_field(tags, FIELD_YEAR, tag + 93, 4, TEXT_LATIN1);
    }
    if (tags->track == 0 && tag[125] == 0 && tag[126] != 0) {
        tags->track = tag[126];
    }
    if (tags->genre[0] == '\0' && tag[127] < GENRE_TABLE_SIZE) {
        copy_ascii(tags->genre, TAG_GENRE_MAX, ID3V1_GENRES[tag[127]]);
    }
}

typedef struct Mp3Frame {
    uint32_t sample_rate;
    uint32_t bitrate;
    uint32_t samples;
    uint32_t length;
    uint32_t side_info;
    uint8_t channels;
} Mp3Frame;

static bool mp3_header(const uint8_t *header, Mp3Frame *frame)
{
    static const uint16_t MPEG1_KBPS[16] = {0,   32,  40,  48,  56,  64,  80,  96,
                                            112, 128, 160, 192, 224, 256, 320, 0};
    static const uint16_t MPEG2_KBPS[16] = {0,  8,  16, 24,  32,  40,  48,  56,
                                            64, 80, 96, 112, 128, 144, 160, 0};
    static const uint32_t RATES[3] = {44100, 48000, 32000};
    if (header[0] != 0xFF || (header[1] & 0xE0) != 0xE0) {
        return false;
    }
    uint32_t version = header[1] >> 3 & 3;
    uint32_t layer = header[1] >> 1 & 3;
    uint32_t bitrate_index = header[2] >> 4;
    uint32_t rate_index = header[2] >> 2 & 3;
    if (version == 1 || layer != 1 || bitrate_index == 0 || bitrate_index == 15 ||
        rate_index == 3) {
        return false;
    }
    bool mpeg1 = version == 3;
    bool mono = header[3] >> 6 == 3;
    frame->bitrate = (uint32_t)(mpeg1 ? MPEG1_KBPS : MPEG2_KBPS)[bitrate_index] * 1000;
    frame->sample_rate = RATES[rate_index] >> (mpeg1 ? 0 : version == 2 ? 1 : 2);
    frame->samples = mpeg1 ? 1152 : 576;
    frame->side_info = mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17);
    frame->channels = mono ? 1 : 2;
    frame->length = (mpeg1 ? 144 : 72) * frame->bitrate / frame->sample_rate +
                    (header[2] >> 1 & 1);
    return frame->length >= 4;
}

static bool confirmed_frame(Reader *reader, uint32_t offset, Mp3Frame *frame)
{
    uint8_t header[4];
    Mp3Frame next;
    if (!read_at(reader, offset, header, 4) || !mp3_header(header, frame)) {
        return false;
    }
    uint32_t following = offset + frame->length;
    if (reader->source->size - offset < frame->length + 4) {
        return true;
    }
    return read_at(reader, following, header, 4) && mp3_header(header, &next);
}

static bool find_mp3_frame(Reader *reader, uint32_t start, uint32_t *found, Mp3Frame *frame)
{
    uint32_t size = reader->source->size;
    uint32_t limit = size - start > MP3_SYNC_SEARCH ? start + MP3_SYNC_SEARCH : size;
    for (uint32_t base = start; base + 4 <= limit; base += MP3_SCAN_CHUNK - 3) {
        uint32_t take = min_u32(MP3_SCAN_CHUNK, size - base);
        uint8_t chunk[MP3_SCAN_CHUNK];
        if (!read_at(reader, base, chunk, take)) {
            return false;
        }
        for (uint32_t index = 0; index + 4 <= take; index++) {
            if (chunk[index] == 0xFF && confirmed_frame(reader, base + index, frame)) {
                *found = base + index;
                return true;
            }
        }
    }
    return false;
}

static uint32_t vbr_frames(Reader *reader, uint32_t offset, const Mp3Frame *frame)
{
    uint32_t take = min_u32(FIELD_BUFFER, reader->source->size - offset);
    const uint8_t *data = reader->buffer;
    if (!read_at(reader, offset, reader->buffer, take)) {
        return 0;
    }
    uint32_t xing = 4 + frame->side_info;
    if (xing + 12 <= take && (same(data + xing, "Xing", 4) || same(data + xing, "Info", 4)) &&
        (be32(data + xing + 4) & 1) != 0) {
        return be32(data + xing + 8);
    }
    if (36 + 18 <= take && same(data + 36, "VBRI", 4)) {
        return be32(data + 36 + 14);
    }
    return 0;
}

static bool has_id3v1(Reader *reader)
{
    uint8_t tag[3];
    uint32_t size = reader->source->size;
    return size >= ID3V1_SIZE && read_at(reader, size - ID3V1_SIZE, tag, 3) && same(tag, "TAG", 3);
}

static bool parse_mp3(Reader *reader, uint32_t start, TrackTags *tags)
{
    uint32_t offset;
    Mp3Frame frame;
    if (!find_mp3_frame(reader, start, &offset, &frame)) {
        return false;
    }
    tags->format = MEDIA_MP3;
    tags->sample_rate = frame.sample_rate;
    tags->channels = frame.channels;
    tags->bits = 16;
    uint32_t frames = vbr_frames(reader, offset, &frame);
    if (frames != 0) {
        tags->duration_ms = (uint32_t)((uint64_t)frames * frame.samples * 1000 / frame.sample_rate);
    } else {
        uint32_t audio = reader->source->size - offset - (has_id3v1(reader) ? ID3V1_SIZE : 0);
        tags->duration_ms = (uint32_t)((uint64_t)audio * 8000 / frame.bitrate);
    }
    return true;
}

static Field info_field(const uint8_t *id)
{
    static const char *const IDS[] = {"INAM", "IART", "IPRD", "IGNR", "ICRD", "ITRK", "IPRT"};
    static const Field FIELDS[] = {FIELD_TITLE, FIELD_ARTIST, FIELD_ALBUM, FIELD_GENRE,
                                   FIELD_YEAR,  FIELD_TRACK,  FIELD_TRACK};
    for (size_t index = 0; index < sizeof FIELDS / sizeof FIELDS[0]; index++) {
        if (same(id, IDS[index], 4)) {
            return FIELDS[index];
        }
    }
    return FIELD_NONE;
}

static void read_wav_info(Reader *reader, uint32_t offset, uint32_t end, TrackTags *tags)
{
    uint8_t header[8];
    if (end - offset < 4 || !read_at(reader, offset, header, 4) || !same(header, "INFO", 4)) {
        return;
    }
    offset += 4;
    while (end - offset >= 8 && read_at(reader, offset, header, 8)) {
        uint32_t size = le32(header + 4);
        offset += 8;
        if (size > end - offset) {
            return;
        }
        Field field = info_field(header);
        uint32_t take = min_u32(size, FIELD_BUFFER);
        if (field != FIELD_NONE && read_at(reader, offset, reader->buffer, take)) {
            store_field(tags, field, reader->buffer, take, TEXT_UTF8);
        }
        offset += size + (size & 1);
    }
}

static void read_wav_format(Reader *reader, uint32_t offset, uint32_t size, TrackTags *tags)
{
    uint8_t format[16];
    if (size >= 16 && read_at(reader, offset, format, 16)) {
        tags->channels = (uint8_t)le16(format + 2);
        tags->sample_rate = le32(format + 4);
        tags->bits = (uint8_t)le16(format + 14);
    }
}

static bool parse_wav(Reader *reader, TrackTags *tags)
{
    uint32_t total = reader->source->size;
    uint32_t offset = 12;
    uint32_t data_size = 0;
    uint8_t header[8];
    while (total - offset >= 8 && read_at(reader, offset, header, 8)) {
        uint32_t size = le32(header + 4);
        offset += 8;
        uint32_t available = min_u32(size, total - offset);
        if (same(header, "fmt ", 4)) {
            read_wav_format(reader, offset, available, tags);
        } else if (same(header, "data", 4)) {
            data_size = available;
        } else if (same(header, "LIST", 4)) {
            read_wav_info(reader, offset, offset + available, tags);
        }
        if (size > total - offset || total - offset - size < (size & 1)) {
            break;
        }
        offset += size + (size & 1);
    }
    uint32_t bytes_per_second = tags->sample_rate * tags->channels * (tags->bits / 8u);
    if (bytes_per_second != 0) {
        tags->duration_ms = (uint32_t)((uint64_t)data_size * 1000 / bytes_per_second);
    }
    tags->format = MEDIA_WAV;
    return true;
}

static bool is_wav(Reader *reader)
{
    uint8_t header[12];
    return read_at(reader, 0, header, 12) && same(header, "RIFF", 4) && same(header + 8, "WAVE", 4);
}

static uint16_t be16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] << 8 | bytes[1]);
}

typedef struct Mp4Box {
    uint8_t type[4];
    uint32_t body;
    uint32_t end;
} Mp4Box;

typedef struct Mp4Track {
    bool sound;
    bool playable;
    uint8_t bits;
    uint32_t timescale;
    uint64_t duration;
    uint32_t sample_rate;
    uint8_t channels;
} Mp4Track;

typedef struct Mp4State {
    TrackTags *tags;
    Mp4Track track;
    uint32_t boxes;
    bool audio_seen;
} Mp4State;

typedef struct BitCursor {
    const uint8_t *data;
    uint32_t length;
    uint32_t bit;
} BitCursor;

static bool mp4_box(const Reader *reader, uint32_t offset, uint32_t end, Mp4Box *box)
{
    uint8_t header[16];
    if (end < offset || end - offset < 8 || !read_at(reader, offset, header, 8)) {
        return false;
    }
    uint32_t available = end - offset;
    uint32_t size = be32(header);
    uint32_t header_size = 8;
    if (size == 1) {
        if (available < 16 || !read_at(reader, offset + 8, header + 8, 8)) {
            return false;
        }
        header_size = 16;
        size = be32(header + 8) != 0 ? available : be32(header + 12);
    } else if (size == 0) {
        size = available;
    }
    if (size < header_size) {
        return false;
    }
    for (uint32_t index = 0; index < 4; index++) {
        box->type[index] = header[4 + index];
    }
    box->body = offset + header_size;
    box->end = offset + min_u32(size, available);
    return true;
}

static uint32_t take_bits(BitCursor *cursor, uint32_t count)
{
    uint32_t value = 0;
    for (uint32_t index = 0; index < count; index++) {
        uint32_t byte = cursor->bit >> 3;
        uint32_t bit = 0;
        if (byte < cursor->length) {
            bit = (uint32_t)(cursor->data[byte] >> (7 - (cursor->bit & 7))) & 1u;
        }
        value = value << 1 | bit;
        cursor->bit++;
    }
    return value;
}

static void read_audio_specific_config(const uint8_t *data, uint32_t length, Mp4Track *track)
{
    static const uint32_t RATES[AAC_RATE_COUNT] = {96000, 88200, 64000, 48000, 44100, 32000,
                                                   24000, 22050, 16000, 12000, 11025, 8000,
                                                   7350};
    BitCursor cursor = {data, length, 0};
    uint32_t object_type = take_bits(&cursor, 5);
    if (object_type == AAC_OBJECT_ESCAPE) {
        object_type = 32 + take_bits(&cursor, 6);
    }
    uint32_t rate_index = take_bits(&cursor, 4);
    uint32_t rate = 0;
    if (rate_index == AAC_EXPLICIT_RATE) {
        rate = take_bits(&cursor, 24);
    } else if (rate_index < AAC_RATE_COUNT) {
        rate = RATES[rate_index];
    }
    uint32_t channels = take_bits(&cursor, 4);
    if (cursor.bit > length * 8u) {
        return;
    }
    track->bits = 16;
    track->playable = object_type == AAC_OBJECT_LC && (channels == 1 || channels == 2);
    track->channels = (uint8_t)channels;
    if (rate != 0) {
        track->sample_rate = rate;
    }
}

static uint32_t descriptor_length(const uint8_t *data, uint32_t length, uint32_t *position,
                                  uint8_t tag)
{
    if (*position >= length || data[*position] != tag) {
        return 0;
    }
    (*position)++;
    uint32_t size = 0;
    for (uint32_t index = 0; index < 4 && *position < length; index++) {
        uint8_t byte = data[(*position)++];
        size = size << 7 | (byte & 0x7Fu);
        if ((byte & 0x80) == 0) {
            return min_u32(size, length - *position);
        }
    }
    return 0;
}

static void read_esds(const uint8_t *data, uint32_t length, Mp4Track *track)
{
    uint32_t position = 4;
    if (descriptor_length(data, length, &position, ES_DESCRIPTOR_TAG) < 3) {
        return;
    }
    uint8_t flags = data[position + 2];
    position += 3;
    if (flags & ES_DEPENDS_FLAG) {
        position += 2;
    }
    if (flags & ES_URL_FLAG) {
        if (position >= length) {
            return;
        }
        position += 1u + data[position];
    }
    if (flags & ES_OCR_FLAG) {
        position += 2;
    }
    if (position >= length ||
        descriptor_length(data, length, &position, DECODER_CONFIG_TAG) < DECODER_CONFIG_SIZE) {
        return;
    }
    position += DECODER_CONFIG_SIZE;
    uint32_t config = descriptor_length(data, length, &position, DECODER_SPECIFIC_TAG);
    if (config >= 2) {
        read_audio_specific_config(data + position, config, track);
    }
}

static void read_alac_config(const uint8_t *data, uint32_t length, Mp4Track *track)
{
    if (length < ALAC_CONFIG_SIZE) {
        return;
    }
    uint32_t frame_length = be32(data);
    uint8_t bit_depth = data[5];
    uint8_t channels = data[9];
    uint32_t sample_rate = be32(data + 20);
    if (frame_length == 0 || frame_length > ALAC_MAX_FRAME || sample_rate == 0 ||
        (channels != 1 && channels != 2) ||
        (bit_depth != 16 && bit_depth != 20 && bit_depth != 24)) {
        return;
    }
    track->playable = true;
    track->bits = bit_depth;
    track->channels = channels;
    track->sample_rate = sample_rate;
}

static void read_stsd(Reader *reader, const Mp4Box *box, Mp4Track *track)
{
    uint8_t *data = reader->buffer;
    uint32_t length = min_u32(box->end - box->body, FIELD_BUFFER);
    if (length < MP4A_CHILDREN || !read_at(reader, box->body, data, length)) {
        return;
    }
    bool alac = same(data + 12, "alac", 4);
    if (!alac && !same(data + 12, "mp4a", 4)) {
        return;
    }
    uint32_t entry_end = 8 + min_u32(be32(data + 8), length - 8);
    uint16_t version = be16(data + 24);
    track->channels = (uint8_t)be16(data + 32);
    track->sample_rate = be32(data + 40) >> 16;
    uint32_t child = MP4A_CHILDREN + (version == 1 ? 16u : version == 2 ? 36u : 0u);
    while (child < entry_end && entry_end - child >= 8) {
        uint32_t size = be32(data + child);
        if (size < 8 || size > entry_end - child) {
            return;
        }
        if (alac && same(data + child + 4, "alac", 4)) {
            read_alac_config(data + child + 12, size < 12 ? 0 : size - 12, track);
            return;
        }
        if (!alac && same(data + child + 4, "esds", 4)) {
            read_esds(data + child + 8, size - 8, track);
            return;
        }
        child += size;
    }
}

static void read_mdhd(Reader *reader, const Mp4Box *box, Mp4Track *track)
{
    uint8_t *data = reader->buffer;
    uint32_t length = min_u32(box->end - box->body, 32);
    if (length < 20 || !read_at(reader, box->body, data, length)) {
        return;
    }
    if (data[0] == 1) {
        if (length == 32) {
            track->timescale = be32(data + 20);
            track->duration = (uint64_t)be32(data + 24) << 32 | be32(data + 28);
        }
    } else {
        track->timescale = be32(data + 12);
        track->duration = be32(data + 16);
    }
}

static void read_hdlr(Reader *reader, const Mp4Box *box, Mp4Track *track)
{
    uint8_t data[12];
    if (box->end - box->body >= 12 && read_at(reader, box->body, data, 12) &&
        same(data + 8, "soun", 4)) {
        track->sound = true;
    }
}

static uint32_t mp4_duration_ms(uint64_t duration, uint32_t timescale)
{
    if (timescale == 0) {
        return 0;
    }
    uint64_t seconds = duration / timescale;
    if (seconds > UINT32_MAX / 1000u) {
        return UINT32_MAX;
    }
    uint64_t total = seconds * 1000u + duration % timescale * 1000u / timescale;
    return total > UINT32_MAX ? UINT32_MAX : (uint32_t)total;
}

static void commit_track(Mp4State *state)
{
    const Mp4Track *track = &state->track;
    if (!track->sound || state->audio_seen) {
        return;
    }
    state->audio_seen = true;
    if (!track->playable) {
        return;
    }
    TrackTags *tags = state->tags;
    tags->format = MEDIA_M4A;
    tags->sample_rate = track->sample_rate;
    tags->channels = track->channels;
    tags->bits = track->bits;
    tags->duration_ms = mp4_duration_ms(track->duration, track->timescale);
}

static Field mp4_field(const uint8_t *type)
{
    static const struct {
        char id[5];
        Field field;
    } FIELDS[] = {
        {"\251nam", FIELD_TITLE}, {"\251ART", FIELD_ARTIST}, {"aART", FIELD_ALBUM_ARTIST},
        {"\251alb", FIELD_ALBUM}, {"\251gen", FIELD_GENRE},  {"\251day", FIELD_YEAR},
    };
    for (size_t index = 0; index < sizeof FIELDS / sizeof FIELDS[0]; index++) {
        if (same(type, FIELDS[index].id, 4)) {
            return FIELDS[index].field;
        }
    }
    return FIELD_NONE;
}

static void read_mp4_number(Reader *reader, uint32_t offset, uint32_t length, uint8_t *target)
{
    uint8_t data[4];
    if (length >= 4 && *target == 0 && read_at(reader, offset, data, 4) && be16(data + 2) < 256) {
        *target = (uint8_t)be16(data + 2);
    }
}

static void read_mp4_genre(Reader *reader, uint32_t offset, uint32_t length, TrackTags *tags)
{
    uint8_t data[2];
    if (length < 2 || tags->genre[0] != '\0' || !read_at(reader, offset, data, 2)) {
        return;
    }
    uint16_t number = be16(data);
    if (number >= 1 && number <= GENRE_TABLE_SIZE) {
        copy_ascii(tags->genre, TAG_GENRE_MAX, ID3V1_GENRES[number - 1]);
    }
}

static void read_mp4_freeform(Reader *reader, TrackTags *tags, const Mp4Box *item)
{
    Field field = FIELD_NONE;
    Mp4Box child;
    uint32_t offset = item->body;
    for (int count = 0; count < 4 && mp4_box(reader, offset, item->end, &child); count++) {
        offset = child.end;
        uint32_t length = child.end - child.body;
        if (same(child.type, "name", 4) && length > 4) {
            uint32_t take = min_u32(length - 4, 40);
            if (!read_at(reader, child.body + 4, reader->buffer, take)) {
                return;
            }
            if (text_key_equals(reader->buffer, take, "REPLAYGAIN_TRACK_GAIN")) {
                field = FIELD_GAIN_TRACK;
            } else if (text_key_equals(reader->buffer, take, "REPLAYGAIN_ALBUM_GAIN")) {
                field = FIELD_GAIN_ALBUM;
            }
        } else if (same(child.type, "data", 4) && field != FIELD_NONE && length > 8) {
            uint32_t take = min_u32(length - 8, 40);
            if (read_at(reader, child.body + 8, reader->buffer, take)) {
                store_field(tags, field, reader->buffer, take, TEXT_UTF8);
            }
            return;
        }
    }
}

static void read_mp4_item(Reader *reader, Mp4State *state, const Mp4Box *item)
{
    TrackTags *tags = state->tags;
    uint8_t header[8];
    Mp4Box data;
    if (same(item->type, "----", 4)) {
        read_mp4_freeform(reader, tags, item);
        return;
    }
    if (!mp4_box(reader, item->body, item->end, &data) || !same(data.type, "data", 4) ||
        data.end - data.body < 8 || !read_at(reader, data.body, header, 8)) {
        return;
    }
    uint32_t kind = be32(header) & 0xFFFFFFu;
    uint32_t start = data.body + 8;
    uint32_t length = data.end - start;
    if (same(item->type, "covr", 4)) {
        if ((kind == MP4_DATA_JPEG || kind == MP4_DATA_PNG) && length != 0 &&
            tags->picture_size == 0) {
            tags->picture_offset = start;
            tags->picture_size = length;
            tags->picture_is_front = true;
        }
    } else if (same(item->type, "trkn", 4)) {
        read_mp4_number(reader, start, length, &tags->track);
    } else if (same(item->type, "disk", 4)) {
        read_mp4_number(reader, start, length, &tags->disc);
    } else if (same(item->type, "gnre", 4)) {
        read_mp4_genre(reader, start, length, tags);
    } else {
        Field field = mp4_field(item->type);
        if (field == FIELD_NONE || kind != MP4_DATA_UTF8) {
            return;
        }
        length = min_u32(length, field == FIELD_YEAR ? 4u : FIELD_BUFFER);
        if (read_at(reader, start, reader->buffer, length)) {
            store_field(tags, field, reader->buffer, length, TEXT_UTF8);
        }
    }
}

static void walk_mp4(Reader *reader, Mp4State *state, uint32_t offset, uint32_t end,
                     uint32_t depth, bool items);

static bool is_mp4_container(const uint8_t *type)
{
    static const char CONTAINERS[][5] = {"moov", "mdia", "minf", "stbl", "udta"};
    for (size_t index = 0; index < sizeof CONTAINERS / sizeof CONTAINERS[0]; index++) {
        if (same(type, CONTAINERS[index], 4)) {
            return true;
        }
    }
    return false;
}

static void visit_mp4_box(Reader *reader, Mp4State *state, const Mp4Box *box, uint32_t depth)
{
    if (same(box->type, "trak", 4)) {
        state->track = (Mp4Track){0};
        walk_mp4(reader, state, box->body, box->end, depth + 1, false);
        commit_track(state);
    } else if (same(box->type, "meta", 4)) {
        uint8_t header[8];
        uint32_t start = box->body;
        if (box->end - start >= 8 && read_at(reader, start, header, 8) &&
            !same(header + 4, "hdlr", 4)) {
            start += 4;
        }
        walk_mp4(reader, state, start, box->end, depth + 1, false);
    } else if (same(box->type, "ilst", 4)) {
        walk_mp4(reader, state, box->body, box->end, depth + 1, true);
    } else if (is_mp4_container(box->type)) {
        walk_mp4(reader, state, box->body, box->end, depth + 1, false);
    } else if (same(box->type, "mdhd", 4)) {
        read_mdhd(reader, box, &state->track);
    } else if (same(box->type, "hdlr", 4)) {
        read_hdlr(reader, box, &state->track);
    } else if (same(box->type, "stsd", 4)) {
        read_stsd(reader, box, &state->track);
    }
}

static void walk_mp4(Reader *reader, Mp4State *state, uint32_t offset, uint32_t end,
                     uint32_t depth, bool items)
{
    Mp4Box box;
    if (depth > MP4_MAX_DEPTH) {
        return;
    }
    while (state->boxes < MP4_BOX_LIMIT && mp4_box(reader, offset, end, &box)) {
        state->boxes++;
        if (items) {
            read_mp4_item(reader, state, &box);
        } else {
            visit_mp4_box(reader, state, &box, depth);
        }
        offset = box.end;
    }
}

static bool is_mp4(Reader *reader)
{
    uint8_t header[8];
    return read_at(reader, 0, header, 8) && same(header + 4, "ftyp", 4);
}

static bool parse_mp4(Reader *reader, TrackTags *tags)
{
    Mp4State state = {0};
    state.tags = tags;
    walk_mp4(reader, &state, 0, reader->source->size, 0, false);
    return tags->format == MEDIA_M4A;
}

bool tags_read(const ByteSource *source, TrackTags *tags)
{
    static Reader reader;
    reader.source = source;
    *tags = (TrackTags){0};
    if (is_mp4(&reader)) {
        return parse_mp4(&reader, tags);
    }
    if (is_wav(&reader)) {
        return parse_wav(&reader, tags);
    }
    uint32_t audio = parse_id3v2(&reader, tags);
    uint8_t magic[4];
    if (read_at(&reader, audio, magic, 4) && same(magic, "fLaC", 4)) {
        parse_flac(&reader, audio, tags);
    } else if (parse_mp3(&reader, audio, tags)) {
        parse_id3v1(&reader, tags);
    }
    resolve_genre(tags);
    return tags->format != MEDIA_UNKNOWN;
}
