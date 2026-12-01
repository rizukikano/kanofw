#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../src/media/mp3.h"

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

static int32_t left[MP3_MAX_BLOCK + 64];
static int32_t right[MP3_MAX_BLOCK + 64];
static Mp3Stream stream;
static Mp3Synthesis synthesis;

int main(int argc, char **argv)
{
    bool fuzz = argc > 2 && strcmp(argv[1], "fuzz") == 0;
    bool seek = argc > 3 && strcmp(argv[1], "seek") == 0;
    uint32_t seek_offset = seek ? (uint32_t)strtoul(argv[2], NULL, 10) : 0;
    if (argc < 2) {
        return 64;
    }
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    for (int index = seek ? 3 : fuzz ? 2 : 1; index < argc; index++) {
        FILE *file = fopen(argv[index], "rb");
        if (file == NULL) {
            return 2;
        }
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        Memory memory = {malloc((size_t)size + 1), (uint32_t)size, 0};
        if (fread(memory.data, 1, (size_t)size, file) != (size_t)size) {
            return 3;
        }
        fclose(file);
        ByteSource source = {read_memory, &memory, memory.size};
        bool opened = mp3_open(&stream, &source, &synthesis);
        if (!fuzz) {
            printf("open=%d rate=%u channels=%u bits=%u audio=%u\n", opened, stream.sample_rate,
                   stream.channels, stream.bits, stream.audio_offset);
            fflush(stdout);
        }
        if (opened && seek) {
            mp3_seek_bytes(&stream, seek_offset);
        }
        for (int guard = 0; opened && guard < 100000; guard++) {
            for (int tail = 0; tail < 64; tail++) {
                left[MP3_MAX_BLOCK + tail] = 0x7EADBEEF;
                right[MP3_MAX_BLOCK + tail] = 0x7EADBEEF;
            }
            int count = mp3_read_block(&stream, left, right, MP3_MAX_BLOCK);
            for (int tail = 0; tail < 64; tail++) {
                if (left[MP3_MAX_BLOCK + tail] != 0x7EADBEEF ||
                    right[MP3_MAX_BLOCK + tail] != 0x7EADBEEF) {
                    return 9;
                }
            }
            if (count <= 0) {
                if (!fuzz) {
                    printf("end=%d\n", count);
                    fflush(stdout);
                }
                break;
            }
            if (!fuzz) {
                for (int sample = 0; sample < count; sample++) {
                    fwrite(&left[sample], 4, 1, stdout);
                    fwrite(&right[sample], 4, 1, stdout);
                }
            }
        }
        free(memory.data);
        if (memory.out_of_range != 0) {
            fprintf(stderr, "%s: %d out-of-range reads\n", argv[index], memory.out_of_range);
            return 9;
        }
        if (!fuzz) {
            return 0;
        }
    }
    return 0;
}
