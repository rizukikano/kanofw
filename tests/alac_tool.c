#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../src/media/alac.h"

enum {
    GUARD = 64,
    MAX_PACKETS = 1 << 16,
    FUZZ_PACKETS = 24
};

typedef struct Memory {
    unsigned char *data;
    uint32_t size;
    int out_of_range;
} Memory;

typedef struct Packet {
    uint32_t offset;
    uint32_t size;
} Packet;

static int32_t left[ALAC_MAX_BLOCK + GUARD];
static int32_t right[ALAC_MAX_BLOCK + GUARD];
static AlacDecoder decoder;
static Packet packets[MAX_PACKETS];
static uint8_t config[64];
static uint32_t state = 12345;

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

static uint32_t random32(void)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static unsigned char *load(const char *path, uint32_t *size)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    fseek(file, 0, SEEK_END);
    long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    unsigned char *data = malloc((size_t)length + 1);
    if (fread(data, 1, (size_t)length, file) != (size_t)length) {
        return NULL;
    }
    fclose(file);
    *size = (uint32_t)length;
    return data;
}

static int load_jobs(const char *path, uint32_t *config_length)
{
    FILE *file = fopen(path, "r");
    char hex[256];
    int count = 0;
    if (file == NULL || fscanf(file, "%255s", hex) != 1) {
        return -1;
    }
    *config_length = (uint32_t)strlen(hex) / 2;
    for (uint32_t i = 0; i < *config_length && i < sizeof(config); i++) {
        unsigned value;
        sscanf(hex + 2 * i, "%2x", &value);
        config[i] = (uint8_t)value;
    }
    while (count < MAX_PACKETS && fscanf(file, "%u %u", &packets[count].offset,
                                         &packets[count].size) == 2) {
        count++;
    }
    fclose(file);
    return count;
}

static int guarded_decode(uint32_t offset, uint32_t size, int capacity)
{
    for (int tail = 0; tail < GUARD; tail++) {
        left[capacity + tail] = 0x7EADBEEF;
        right[capacity + tail] = 0x7EADBEEF;
    }
    int count = alac_decode_packet(&decoder, offset, size, left, right, capacity);
    for (int tail = 0; tail < GUARD; tail++) {
        if (left[capacity + tail] != 0x7EADBEEF || right[capacity + tail] != 0x7EADBEEF) {
            fprintf(stderr, "write beyond capacity %d\n", capacity);
            exit(9);
        }
    }
    if (count > capacity) {
        fprintf(stderr, "count %d above capacity %d\n", count, capacity);
        exit(9);
    }
    return count;
}

static int run_decode(Memory *memory, int count, uint32_t config_length)
{
    ByteSource source = {read_memory, memory, memory->size};
    if (!alac_configure(&decoder, &source, config, config_length)) {
        fprintf(stderr, "configure failed\n");
        return 4;
    }
    for (int index = 0; index < count; index++) {
        int frames = guarded_decode(packets[index].offset, packets[index].size, ALAC_MAX_BLOCK);
        if (frames < 0) {
            fprintf(stderr, "packet %d failed\n", index);
            return 5;
        }
        for (int sample = 0; sample < frames; sample++) {
            fwrite(&left[sample], 4, 1, stdout);
            fwrite(&right[sample], 4, 1, stdout);
        }
    }
    return 0;
}

static int run_fuzz(Memory *memory, int count, uint32_t config_length, int iterations)
{
    ByteSource source = {read_memory, memory, memory->size};
    unsigned char *original = malloc(memory->size + 1);
    uint8_t good[64];
    memcpy(original, memory->data, memory->size);
    memcpy(good, config, sizeof(good));
    if (count > FUZZ_PACKETS) {
        count = FUZZ_PACKETS;
    }
    for (int round = 0; round < iterations; round++) {
        memcpy(config, good, sizeof(good));
        if (round % 8 == 7 && config_length > 0) {
            config[random32() % config_length] ^= (uint8_t)(1u << (random32() % 8));
        }
        if (!alac_configure(&decoder, &source, config, config_length)) {
            continue;
        }
        for (int index = 0; index < count; index++) {
            Packet packet = packets[index];
            memcpy(memory->data, original, memory->size);
            uint32_t flips = 1 + random32() % 4;
            for (uint32_t flip = 0; flip < flips && packet.size > 0; flip++) {
                uint32_t limit = round % 3 == 0 && packet.size > 64 ? 64 : packet.size;
                memory->data[packet.offset + random32() % limit] ^= (uint8_t)(1u << (random32() % 8));
            }
            if (round % 5 == 4 && packet.size > 1) {
                packet.size = 1 + random32() % packet.size;
            }
            int capacity = round % 7 == 6 ? 1 + (int)(random32() % ALAC_MAX_BLOCK) : ALAC_MAX_BLOCK;
            guarded_decode(packet.offset, packet.size, capacity);
        }
    }
    memcpy(memory->data, original, memory->size);
    free(original);
    return memory->out_of_range != 0 ? 9 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        return 64;
    }
    if (strcmp(argv[1], "size") == 0) {
        printf("%u\n", (unsigned)sizeof(AlacDecoder));
        return 0;
    }
    if (argc < 4) {
        return 64;
    }
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    Memory memory = {NULL, 0, 0};
    memory.data = load(argv[2], &memory.size);
    uint32_t config_length = 0;
    int count = load_jobs(argv[3], &config_length);
    if (memory.data == NULL || count < 0) {
        return 2;
    }
    if (strcmp(argv[1], "fuzz") == 0) {
        state = argc > 4 ? (uint32_t)atoi(argv[4]) | 1u : state;
        return run_fuzz(&memory, count, config_length, argc > 5 ? atoi(argv[5]) : 300);
    }
    return run_decode(&memory, count, config_length);
}
