#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/media/alac.h"
#include "../src/media/mp4.h"

enum {
    BLOCK = 4608
};

static bool read_file(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    FILE *file = context;
    return fseek(file, (long)offset, SEEK_SET) == 0 && fread(buffer, 1, length, file) == length;
}

static Mp4Track track;
static AlacDecoder decoder;
static int32_t left[BLOCK];
static int32_t right[BLOCK];

int main(int argc, char **argv)
{
    FILE *file = argc >= 2 ? fopen(argv[1], "rb") : NULL;
    uint32_t first = argc >= 3 ? (uint32_t)strtoul(argv[2], NULL, 10) : 0;
    if (file == NULL) {
        return 3;
    }
    _setmode(_fileno(stdout), _O_BINARY);
    fseek(file, 0, SEEK_END);
    ByteSource source = {read_file, file, (uint32_t)ftell(file)};
    bool opened = mp4_open(&track, &source);
    bool lossless = opened && track.codec == MP4_CODEC_ALAC &&
                    alac_configure(&decoder, &source, track.config, track.config_length);
    printf("open=%d codec=%d rate=%u channels=%u bits=%u frame=%u packets=%u duration=%u\n", opened,
           opened ? (int)track.codec : 0, lossless ? decoder.sample_rate : 0,
           lossless ? decoder.channels : 0, lossless ? decoder.bits : 0,
           lossless ? decoder.frame_length : 0, opened ? track.sample_count : 0,
           opened ? mp4_duration_ms(&track) : 0);
    fflush(stdout);
    uint32_t offset;
    uint32_t size;
    for (uint32_t packet = first; lossless && mp4_sample(&track, packet, &offset, &size); packet++) {
        int count = alac_decode_packet(&decoder, offset, size, left, right, BLOCK);
        if (count <= 0) {
            fprintf(stderr, "packet %u failed\n", packet);
            return 4;
        }
        for (int index = 0; index < count; index++) {
            int32_t pair[2] = {left[index], right[index]};
            fwrite(pair, sizeof pair, 1, stdout);
        }
    }
    return 0;
}
