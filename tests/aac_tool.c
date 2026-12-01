#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "../src/media/aac.h"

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

static int32_t left[AAC_MAX_BLOCK + 64];
static int32_t right[AAC_MAX_BLOCK + 64];
static AacStream stream;
static Mp4Track track;

typedef struct Stats {
    uint32_t blocks;
    uint32_t sequence[4];
    uint32_t mid_side;
    uint32_t intensity;
    uint32_t noise;
    uint32_t tns;
    uint32_t pulse;
    uint32_t books[16];
} Stats;

static void collect(Stats *stats, const AacStream *aac)
{
    stats->blocks++;
    stats->sequence[aac->channel[0].info.sequence & 3]++;
    if (aac->ms_present != 0 && aac->channels == 2) {
        stats->mid_side++;
    }
    for (int index = 0; index < aac->channels; index++) {
        const AacChannel *channel = &aac->channel[index];
        for (int group = 0; group < channel->info.group_count; group++) {
            for (int band = 0; band < channel->info.max_sfb; band++) {
                int book = channel->codebook[group][band] & 15;
                stats->books[book]++;
                stats->noise += book == 13;
                stats->intensity += index == 1 && book >= 14;
            }
        }
        stats->tns += channel->tns_count != 0;
        stats->pulse += channel->pulse_count != 0;
    }
}

static void print_stats(const Stats *stats)
{
    printf("blocks=%u long=%u start=%u short=%u stop=%u ms=%u is=%u pns=%u tns=%u pulse=%u books=",
           stats->blocks, stats->sequence[0], stats->sequence[1], stats->sequence[2],
           stats->sequence[3], stats->mid_side, stats->intensity, stats->noise, stats->tns,
           stats->pulse);
    for (int book = 0; book < 16; book++) {
        printf("%s%u", book ? "," : "", stats->books[book]);
    }
    printf("\n");
}

static bool load(const char *path, Memory *memory)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    memory->data = malloc((size_t)size + 1);
    memory->size = (uint32_t)size;
    memory->out_of_range = 0;
    bool good = memory->data != NULL && fread(memory->data, 1, (size_t)size, file) == (size_t)size;
    fclose(file);
    return good;
}

static int run_mp4(const char *path)
{
    Memory memory;
    if (!load(path, &memory)) {
        return 2;
    }
    ByteSource source = {read_memory, &memory, memory.size};
    bool opened = mp4_open(&track, &source);
    printf("open=%d codec=%d samples=%u timescale=%u duration=%llu channels=%u rate=%u config=",
           opened, (int)track.codec, track.sample_count, track.timescale,
           (unsigned long long)track.duration, track.entry_channels, track.entry_sample_rate);
    for (int index = 0; index < track.config_length; index++) {
        printf("%02x", track.config[index]);
    }
    printf(" duration_ms=%u\n", mp4_duration_ms(&track));
    if (!opened) {
        return 0;
    }
    uint32_t count = track.sample_count;
    uint32_t *offsets = malloc(sizeof(uint32_t) * (size_t)count);
    uint32_t *sizes = malloc(sizeof(uint32_t) * (size_t)count);
    if (offsets == NULL || sizes == NULL) {
        return 3;
    }
    uint64_t total = 0;
    uint32_t good = 0;
    for (uint32_t index = 0; index < count; index++) {
        if (!mp4_sample(&track, index, &offsets[index], &sizes[index])) {
            break;
        }
        total += sizes[index];
        good++;
    }
    uint32_t mismatches = 0;
    uint32_t state = 12345;
    for (uint32_t step = 0; step < 4000 && good > 0; step++) {
        state = state * 1664525u + 1013904223u;
        uint32_t index = step % 3 == 0 ? good - 1 - (step / 3) % good : (state >> 8) % good;
        uint32_t offset;
        uint32_t size;
        if (!mp4_sample(&track, index, &offset, &size) || offset != offsets[index] ||
            size != sizes[index]) {
            mismatches++;
        }
    }
    uint32_t past;
    uint32_t past_size;
    bool past_ok = mp4_sample(&track, count, &past, &past_size);
    printf("walked=%u total=%llu first=%u last_end=%u mismatches=%u past=%d\n", good,
           (unsigned long long)total, good ? offsets[0] : 0,
           good ? offsets[good - 1] + sizes[good - 1] : 0, mismatches, past_ok);
    for (uint32_t index = 0; index < good; index++) {
        printf("%u %u\n", offsets[index], sizes[index]);
    }
    free(offsets);
    free(sizes);
    free(memory.data);
    return memory.out_of_range != 0 ? 9 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        return 64;
    }
    if (argc > 2 && strcmp(argv[1], "mp4") == 0) {
        return run_mp4(argv[2]);
    }
    bool fuzz = argc > 2 && strcmp(argv[1], "fuzz") == 0;
    bool seek = argc > 3 && strcmp(argv[1], "seek") == 0;
    bool limit = argc > 3 && strcmp(argv[1], "limit") == 0;
    bool capacity_mode = argc > 3 && strcmp(argv[1], "cap") == 0;
    uint32_t argument = (seek || limit || capacity_mode) ? (uint32_t)strtoul(argv[2], NULL, 10) : 0;
    int guard_limit = fuzz ? 5000 : 100000;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    for (int index = (seek || limit || capacity_mode) ? 3 : fuzz ? 2 : 1; index < argc; index++) {
        Memory memory;
        if (!load(argv[index], &memory)) {
            return 2;
        }
        ByteSource source = {read_memory, &memory, memory.size};
        bool opened = aac_open(&stream, &source);
        if (!fuzz) {
            printf("open=%d rate=%u channels=%u bits=%u duration=%u struct=%zu\n", opened,
                   stream.sample_rate, stream.channels, stream.bits,
                   opened ? aac_duration_ms(&stream) : 0, sizeof stream);
            fflush(stdout);
        }
        if (opened && capacity_mode) {
            int result = aac_read_block(&stream, left, right, (int)argument);
            printf("capacity_result=%d\n", result);
            return 0;
        }
        if (opened && seek) {
            aac_seek_ms(&stream, argument);
        }
        Stats stats;
        memset(&stats, 0, sizeof stats);
        int errors = 0;
        uint32_t blocks = 0;
        for (int guard = 0; opened && guard < guard_limit; guard++) {
            if (limit && blocks >= argument) {
                break;
            }
            for (int tail = 0; tail < 64; tail++) {
                left[AAC_MAX_BLOCK + tail] = 0x7EADBEEF;
                right[AAC_MAX_BLOCK + tail] = 0x7EADBEEF;
            }
            int count = aac_read_block(&stream, left, right, AAC_MAX_BLOCK);
            for (int tail = 0; tail < 64; tail++) {
                if (left[AAC_MAX_BLOCK + tail] != 0x7EADBEEF ||
                    right[AAC_MAX_BLOCK + tail] != 0x7EADBEEF) {
                    return 9;
                }
            }
            if (count == AAC_ERROR) {
                errors++;
                continue;
            }
            if (count <= 0) {
                break;
            }
            blocks++;
            collect(&stats, &stream);
            if (!fuzz) {
                for (int sample = 0; sample < count; sample++) {
                    if (left[sample] < -32768 || left[sample] > 32767 || right[sample] < -32768 ||
                        right[sample] > 32767) {
                        return 8;
                    }
                    fwrite(&left[sample], 4, 1, stdout);
                    fwrite(&right[sample], 4, 1, stdout);
                }
            }
        }
        if (!fuzz && opened) {
            printf("end=0 errors=%d ", errors);
            print_stats(&stats);
            fflush(stdout);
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
