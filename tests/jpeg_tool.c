#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../src/media/jpeg.h"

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

static int rows_allowed;

static bool keep_going(void *context)
{
    (void)context;
    return rows_allowed-- > 0;
}

int main(int argc, char **argv)
{
    static uint16_t pixels[JPEG_MAX_SIDE * JPEG_MAX_SIDE + 64];
    static uint8_t chroma_scratch[JPEG_SCRATCH_BYTES + 64];
    memset(chroma_scratch, 0x5A, sizeof chroma_scratch);
    jpeg_set_scratch(chroma_scratch, JPEG_SCRATCH_BYTES);
    if (argc < 3) {
        return 64;
    }
    bool quiet = strcmp(argv[1], "fuzz") == 0;
    int max_side = quiet ? JPEG_MAX_SIDE : atoi(argv[1]);
    rows_allowed = argc > 3 && !quiet ? atoi(argv[3]) : 1 << 30;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    for (int index = 2; index < (quiet ? argc : 3); index++) {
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
        for (int guard = 0; guard < 64; guard++) {
            pixels[JPEG_MAX_SIDE * JPEG_MAX_SIDE + guard] = 0xBEEF;
        }
        ByteSource source = {read_memory, &memory, memory.size};
        JpegOutput output = {pixels, max_side, 0, keep_going, NULL};
        JpegResult result = jpeg_decode_square(&source, 0, memory.size, &output);
        free(memory.data);
        for (int guard = 0; guard < 64; guard++) {
            if (pixels[JPEG_MAX_SIDE * JPEG_MAX_SIDE + guard] != 0xBEEF || chroma_scratch[JPEG_SCRATCH_BYTES + guard] != 0x5A) {
                return 9;
            }
        }
        if (memory.out_of_range != 0 || output.side > max_side) {
            return 9;
        }
        if (!quiet) {
            unsigned char header[2] = {(unsigned char)result, (unsigned char)output.side};
            fwrite(header, 1, 2, stdout);
            fwrite(pixels, 2, (size_t)(output.side * output.side), stdout);
        }
    }
    return 0;
}
