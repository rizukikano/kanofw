#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../src/media/png.h"

typedef struct Memory {
    unsigned char *data;
    uint32_t size;
    int out_of_range;
    int reads;
} Memory;

static bool read_memory(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    Memory *memory = context;
    memory->reads++;
    if (offset > memory->size || length > memory->size - offset) {
        memory->out_of_range++;
        return false;
    }
    memcpy(buffer, memory->data + offset, length);
    return true;
}

static uint16_t pixels[JPEG_MAX_SIDE * JPEG_MAX_SIDE + 64];
static uint8_t decoder_area[40000];
static uint8_t window[PNG_WINDOW_BYTES + 64];

typedef struct Abort {
    int calls;
    int stop_after;
} Abort;

static bool keep_going(void *context)
{
    Abort *state = context;
    return ++state->calls <= state->stop_after;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        return 64;
    }
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    png_set_memory(decoder_area, sizeof decoder_area);
    bool fuzz = strcmp(argv[1], "fuzz") == 0;
    int max_side = atoi(argv[2]);
    int stop_after = fuzz ? 1 << 30 : atoi(argv[3]);
    for (int index = fuzz ? 3 : 4; index < argc; index++) {
        FILE *file = fopen(argv[index], "rb");
        if (file == NULL) {
            return 2;
        }
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        Memory memory = {malloc((size_t)size + 1), (uint32_t)size, 0, 0};
        if (fread(memory.data, 1, (size_t)size, file) != (size_t)size) {
            return 3;
        }
        fclose(file);
        ByteSource source = {read_memory, &memory, memory.size};
        for (size_t guard = 0; guard < 64; guard++) {
            pixels[JPEG_MAX_SIDE * JPEG_MAX_SIDE + guard] = 0xBEEF;
            window[PNG_WINDOW_BYTES + guard] = 0xAB;
        }
        Abort abort_state = {0, stop_after};
        JpegOutput output = {pixels, max_side, 0, keep_going, &abort_state};
        JpegResult result = png_decode_square(&source, 0, memory.size, &output, window, PNG_WINDOW_BYTES);
        for (size_t guard = 0; guard < 64; guard++) {
            if (pixels[JPEG_MAX_SIDE * JPEG_MAX_SIDE + guard] != 0xBEEF || window[PNG_WINDOW_BYTES + guard] != 0xAB) {
                return 9;
            }
        }
        if (memory.out_of_range != 0) {
            fprintf(stderr, "%s: out of range reads\n", argv[index]);
            return 9;
        }
        if (!fuzz) {
            printf("result=%d side=%d\n", (int)result, output.side);
            fflush(stdout);
            if (result == JPEG_OK) {
                fwrite(pixels, 2, (size_t)output.side * (size_t)output.side, stdout);
            }
        }
        free(memory.data);
        if (!fuzz) {
            return 0;
        }
    }
    return 0;
}
