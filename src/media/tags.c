#include "tags.h"

#include <stddef.h>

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
    GENRE_TABLE_SIZE = 80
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
    FIELD_GENRE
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

static void store_number(TrackTags *tags, Field field, const char *text)
{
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

static void read_id3_frame(Reader *reader, TrackTags *tags, const uint8_t *header,
                           uint32_t data, uint32_t size, bool short_ids)
{
    if (short_ids ? same(header, "PIC", 3) : same(header, "APIC", 4)) {
        read_id3_picture(reader, tags, data, size, short_ids);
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

bool tags_read(const ByteSource *source, TrackTags *tags)
{
    static Reader reader;
    reader.source = source;
    *tags = (TrackTags){0};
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
