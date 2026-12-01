#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/media/tags.h"

typedef struct Memory {
    unsigned char *data;
    uint32_t size;
    int out_of_range;
} Memory;

static bool read_memory(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    Memory *memory = context;
    if (offset > memory->size || length > memory->size - offset) {
        memory->out_of_range++;
        return false;
    }
    memcpy(buffer, memory->data + offset, length);
    return true;
}

static void print_tags(const TrackTags *tags)
{
    static const char *const FORMATS[] = {"unknown", "flac", "mp3", "wav", "m4a"};
    printf("format=%s\ntitle=%s\nartist=%s\nalbum=%s\nalbum_artist=%s\ngenre=%s\n",
           FORMATS[tags->format], tags->title, tags->artist, tags->album, tags->album_artist,
           tags->genre);
    printf("year=%u\ntrack=%u\ndisc=%u\nduration_ms=%u\nsample_rate=%u\nchannels=%u\nbits=%u\n",
           tags->year, tags->track, tags->disc, tags->duration_ms, tags->sample_rate,
           tags->channels, tags->bits);
    printf("gain_flags=%u\ngain_track=%d\ngain_album=%d\n", tags->gain_flags, tags->gain_track_cb,
           tags->gain_album_cb);
    printf("picture_offset=%u\npicture_size=%u\npicture_front=%d\n", tags->picture_offset,
           tags->picture_size, tags->picture_is_front);
}

int main(int argc, char **argv)
{
    for (int index = 1; index < argc; index++) {
        if (strcmp(argv[index], "--quiet") == 0) {
            continue;
        }
        FILE *file = fopen(argv[index], "rb");
        if (file == NULL) {
            return 2;
        }
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        Memory memory = {malloc((size_t)size + 1), (uint32_t)size, 0};
        size_t got = fread(memory.data, 1, (size_t)size, file);
        fclose(file);
        if (got != (size_t)size) {
            return 3;
        }
        ByteSource source = {read_memory, &memory, memory.size};
        TrackTags tags;
        bool known = tags_read(&source, &tags);
        if (argc == 2) {
            print_tags(&tags);
        }
        free(memory.data);
        if (memory.out_of_range != 0) {
            fprintf(stderr, "%s: %d out-of-range reads\n", argv[index], memory.out_of_range);
            return 9;
        }
        if (argc == 2) {
            return known ? 0 : 1;
        }
    }
    return 0;
}
