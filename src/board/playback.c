#include "audio.h"

#include <stddef.h>

#include "aac.h"
#include "alac.h"
#include "core1.h"
#include "dac.h"
#include "dmac.h"
#include "eq.h"
#include "fat.h"
#include "flac.h"
#include "index.h"
#include "library_view.h"
#include "mp3.h"
#include "mp4.h"
#include "wav.h"
#include "pcm_ring.h"
#include "replay_gain.h"
#include "radio.h"
#include "timing.h"

#define I2S_TXDR_ADDRESS 0x40030024u
#define DMA_CONTROL_LOW_LOOPED 0x18909124u

enum {
    RING_BLOCKS = 9,
    BLOCK_WORDS = 4088,
    RING_WORDS = RING_BLOCKS * BLOCK_WORDS,
    RING_FRAMES = RING_WORDS / 2,
    WORDS_PER_FRAME = 2,
    VOLUME_LEVEL_NUMERATOR = 3,
    VOLUME_LEVEL_DENOMINATOR = 2,
    RAMP_STEP = 6,
    RAMP_SERVICE_WAIT_US = 1500,
    PREFILL_PERCENT = 75,
    VOLUME_MAX = 30,
    ROUTE_LEAD_DIVISOR = 200,
    ROUTE_FADE_DIVISOR = 100,
    ROUTE_SETTLE_MS = 20,
    REFILL_FRAMES = 1024,
    BLOCK_PENDING = -1000,
    MAX_OUTPUT_BITS = 24,
    DRAIN_LIMIT_MS = 500
};

typedef struct AlacStream {
    Mp4Track track;
    uint32_t next_packet;
} AlacStream;

typedef struct PlaybackMemory {
    TrackTags tags;
    int32_t left[FLAC_MAX_BLOCK];
    int32_t right[FLAC_MAX_BLOCK];
    union {
        Mp3Stream mp3;
        WavStream wav;
        AlacStream alac;
        AacStream aac;
    } stream;
} PlaybackMemory;

static uint32_t *ring_storage;
static DmaItem items[RING_BLOCKS];
static PcmRing ring;
static PlaybackMemory *memory;
static ByteSource source;
static FatEntry file;
static bool output_up;
static uint32_t output_rate;
static int shift;
static MediaFormat format;
static uint32_t audio_offset;
static uint32_t track_rate;
static bool playing;
static bool paused;
static bool ended;
static bool end_reported;
static union {
    FlacStream flac;
    AlacDecoder alac;
    Mp3Work mp3;
} fast_stream;
static bool lossless_m4a;
static bool decoding_done;
static int pending_offset;
static int pending_count;
static int64_t base_frames;
static uint32_t duration_ms;
extern const char *service_region;
static uint32_t last_service_ms;
static uint8_t track_bits;
static uint32_t worst_gap_ms;
static const char *worst_region;
static uint32_t decode_us;
static uint32_t card_us;
static uint32_t card_percent;
static uint32_t decoded_frames;
static Eq eq;
static EqSettings eq_settings;
static uint32_t buffer_dropouts;
static uint32_t fifo_dropouts;
static int volume_level;
static bool bluetooth_active;
static bool streaming;
static uint32_t bluetooth_gain;
static uint32_t replay_factor;
static int replay_mode;
static bool high_gain;
static bool on_core1;
static uint32_t started_ms;
static bool core1_waiting;
static uint32_t core1_posted_us;
static uint8_t replay_flags;
static int16_t replay_track_cb;
static int16_t replay_album_cb;
static uint8_t target_volume;
static uint8_t applied_volume;

uint32_t playback_memory_needed(void)
{
    return sizeof(PlaybackMemory);
}

uint32_t playback_ring_bytes(void)
{
    return RING_WORDS * sizeof(uint32_t);
}

void playback_set_ring(void *area, uint32_t bytes)
{
    ring_storage = bytes >= RING_WORDS * sizeof(uint32_t) ? area : NULL;
}

void playback_set_memory(void *area, uint32_t bytes)
{
    memory = bytes >= sizeof(PlaybackMemory) ? area : NULL;
    target_volume = DAC_MUTED;
    applied_volume = DAC_MUTED;
}

static uint32_t read_frame(void)
{
    uint32_t address = dmac_source();
    uint32_t base = (uint32_t)(uintptr_t)ring_storage;
    if (address < base || address >= base + RING_WORDS * sizeof(uint32_t)) {
        return 0;
    }
    return (address - base) / (WORDS_PER_FRAME * 4);
}

static bool file_read(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    (void)context;
    uint32_t started = micros();
    bool read = fat_read(library_view_fat(), &file, offset, buffer, length) == length;
    card_us += micros() - started;
    return read;
}

static void build_dma_items(void)
{
    for (uint32_t index = 0; index < RING_BLOCKS; index++) {
        items[index] = (DmaItem){
            .source = (uint32_t)(uintptr_t)ring_storage + index * BLOCK_WORDS * 4,
            .destination = I2S_TXDR_ADDRESS,
            .next = (uint32_t)(uintptr_t)&items[(index + 1) % RING_BLOCKS],
            .control_low = DMA_CONTROL_LOW_LOOPED,
            .control_high = BLOCK_WORDS,
            .unused = 0,
        };
    }
}

static void apply_gain(int32_t *left, int32_t *right, int count, uint32_t gain)
{
    for (int index = 0; index < count; index++) {
        left[index] = (int32_t)(((int64_t)left[index] * gain) >> 16);
        right[index] = (int32_t)(((int64_t)right[index] * gain) >> 16);
    }
}

static int fall_back_to_core0(uint32_t resume)
{
    on_core1 = false;
    core1_waiting = false;
    if (!flac_open(&fast_stream.flac, &source)) {
        return FLAC_ERROR;
    }
    flac_seek_bytes(&fast_stream.flac, resume);
    return flac_read_block(&fast_stream.flac, memory->left, memory->right, FLAC_MAX_BLOCK);
}

static int read_core1_block(void)
{
    if (!core1_waiting) {
        core1_post(CORE1_BLOCK, 0, memory->left, memory->right, FLAC_MAX_BLOCK);
        core1_waiting = true;
        core1_posted_us = micros();
    }
    int32_t result;
    Core1Poll poll = core1_poll(&source, &result);
    if (poll == CORE1_BUSY) {
        return BLOCK_PENDING;
    }
    core1_waiting = false;
    if (poll == CORE1_FAILED) {
        return fall_back_to_core0(core1_control()->read_offset);
    }
    decode_us += micros() - core1_posted_us;
    return result;
}

static int read_block(void)
{
    if (format == MEDIA_MP3) {
        return mp3_read_block(&memory->stream.mp3, memory->left, memory->right, FLAC_MAX_BLOCK);
    }
    if (format == MEDIA_FLAC && on_core1) {
        return read_core1_block();
    }
    if (format == MEDIA_FLAC) {
        return flac_read_block(&fast_stream.flac, memory->left, memory->right, FLAC_MAX_BLOCK);
    }
    if (format == MEDIA_M4A && !lossless_m4a) {
        return aac_read_block(&memory->stream.aac, memory->left, memory->right, FLAC_MAX_BLOCK);
    }
    if (format == MEDIA_M4A) {
        AlacStream *alac = &memory->stream.alac;
        uint32_t offset;
        uint32_t size;
        if (!mp4_sample(&alac->track, alac->next_packet, &offset, &size)) {
            return 0;
        }
        alac->next_packet++;
        return alac_decode_packet(&fast_stream.alac, offset, size, memory->left, memory->right,
                                  FLAC_MAX_BLOCK);
    }
    int count = wav_read_block(&memory->stream.wav, memory->left, memory->right, FLAC_MAX_BLOCK);
    int extra = memory->stream.wav.bits - track_bits;
    for (int index = 0; extra > 0 && index < count; index++) {
        memory->left[index] >>= extra;
        memory->right[index] >>= extra;
    }
    return count;
}

static void apply_replay(int32_t *left, int32_t *right, int count)
{
    int32_t limit = (int32_t)((1u << (track_bits - 1)) - 1);
    for (int index = 0; index < count; index++) {
        int64_t first = ((int64_t)left[index] * replay_factor) >> 16;
        int64_t second = ((int64_t)right[index] * replay_factor) >> 16;
        left[index] = (int32_t)(first > limit ? limit : first < -limit - 1 ? -limit - 1 : first);
        right[index] = (int32_t)(second > limit ? limit : second < -limit - 1 ? -limit - 1 : second);
    }
}

static bool decode_into_ring(void)
{
    if (pending_count == 0) {
        uint32_t started = micros();
        int count = read_block();
        if (count == BLOCK_PENDING) {
            return false;
        }
        if (count <= 0) {
            decoding_done = true;
            return false;
        }
        if (replay_factor != 0 && replay_factor != REPLAY_UNITY) {
            apply_replay(memory->left, memory->right, count);
        }
        eq_process(&eq, memory->left, memory->right, count, track_bits);
        if (bluetooth_active) {
            apply_gain(memory->left, memory->right, count, bluetooth_gain);
        }
        pending_offset = 0;
        pending_count = count;
        decode_us += micros() - started;
        decoded_frames += (uint32_t)count;
    }
    uint32_t wrote = pcm_ring_write(&ring, memory->left + pending_offset,
                                    memory->right + pending_offset, (uint32_t)pending_count, shift);
    pending_offset += (int)wrote;
    pending_count -= (int)wrote;
    return true;
}

static void silence_ring_ahead(void)
{
    pcm_ring_update(&ring, read_frame());
    pcm_ring_fade_out(&ring, output_rate / ROUTE_LEAD_DIVISOR, output_rate / ROUTE_FADE_DIVISOR);
}

static void enter_bluetooth(void)
{
    silence_ring_ahead();
    pending_count = 0;
    delay_ms(ROUTE_SETTLE_MS);
    bluetooth_gain = pcm_gain_for_level(volume_level, VOLUME_MAX);
    bluetooth_active = true;
    wireless_set_route(true);
}

static void leave_bluetooth(void)
{
    silence_ring_ahead();
    pending_count = 0;
    wireless_set_route(false);
    bluetooth_active = false;
    dac_set_volume_value(applied_volume);
}

static void follow_route(void)
{
    bool connected = wireless_connected();
    if (connected && !bluetooth_active) {
        enter_bluetooth();
    } else if (!connected && bluetooth_active) {
        leave_bluetooth();
    }
}

void playback_service(void)
{
    if (!output_up) {
        return;
    }
    uint32_t now = millis();
    if (playing && !paused && now - last_service_ms > worst_gap_ms) {
        worst_gap_ms = now - last_service_ms;
        worst_region = service_region;
    }
    last_service_ms = now;
    follow_route();
    uint32_t underruns = ring.underruns;
    pcm_ring_update(&ring, read_frame());
    bool audible = playing && !paused;
    if (audible && !decoding_done && ring.underruns != underruns) {
        buffer_dropouts++;
    }
    if (i2s_take_underrun() && audible) {
        fifo_dropouts++;
    }
    if (!playing || paused || memory == NULL) {
        return;
    }
    while (!decoding_done && pcm_ring_free(&ring) >= (pending_count > 0 ? 1u : REFILL_FRAMES) &&
           decode_into_ring()) {
    }
    if (decoding_done && pending_count == 0) {
        ended = ended || !end_reported;
        end_reported = true;
        playing = ring.queued != 0;
    }
}

static void ramp_volume(uint8_t target)
{
    while (applied_volume != target) {
        uint8_t distance = applied_volume > target ? applied_volume - target : target - applied_volume;
        uint8_t step = distance > RAMP_STEP ? RAMP_STEP : distance;
        applied_volume = applied_volume > target ? (uint8_t)(applied_volume - step)
                                                  : (uint8_t)(applied_volume + step);
        dac_set_volume_value(applied_volume);
        delay_us(RAMP_SERVICE_WAIT_US);
        playback_service();
    }
}

static void close_output(void)
{
    if (!output_up) {
        return;
    }
    if (bluetooth_active) {
        wireless_set_route(false);
        bluetooth_active = false;
    }
    dmac_stop();
    dac_stop();
    output_up = false;
    applied_volume = DAC_MUTED;
}

static void prefill(void)
{
    uint32_t wanted = RING_FRAMES * PREFILL_PERCENT / 100;
    while (!decoding_done && ring.queued < wanted) {
        decode_into_ring();
    }
}

static bool open_output(uint32_t rate)
{
    if (ring_storage == NULL || dac_start(rate) != DAC_OK) {
        return false;
    }
    dac_set_gain(high_gain);
    output_up = true;
    output_rate = rate;
    pcm_ring_init(&ring, ring_storage, RING_FRAMES);
    prefill();
    build_dma_items();
    if (!dmac_present() || !dmac_start_ring(items, RING_BLOCKS)) {
        close_output();
        return false;
    }
    i2s_start_dma();
    i2s_take_underrun();
    dac_output_on();
    applied_volume = DAC_MUTED;
    return true;
}

static bool open_m4a(uint32_t *rate)
{
    AlacStream *alac = &memory->stream.alac;
    lossless_m4a = mp4_open(&alac->track, &source) && alac->track.codec == MP4_CODEC_ALAC;
    audio_offset = 0;
    if (lossless_m4a) {
        if (!alac_configure(&fast_stream.alac, &source, alac->track.config,
                            alac->track.config_length)) {
            return false;
        }
        alac->next_packet = 0;
        *rate = fast_stream.alac.sample_rate;
        track_bits = fast_stream.alac.bits;
        duration_ms = mp4_duration_ms(&alac->track);
    } else {
        AacStream *aac = &memory->stream.aac;
        if (!aac_open(aac, &source)) {
            return false;
        }
        *rate = aac->sample_rate;
        track_bits = aac->bits;
        duration_ms = aac_duration_ms(aac);
    }
    shift = 32 - track_bits;
    return true;
}

static uint32_t seek_m4a(uint32_t position_ms)
{
    if (!lossless_m4a) {
        aac_seek_ms(&memory->stream.aac, position_ms);
        return position_ms;
    }
    AlacStream *alac = &memory->stream.alac;
    uint64_t frame = (uint64_t)position_ms * track_rate / 1000;
    alac->next_packet = (uint32_t)(frame / fast_stream.alac.frame_length);
    return (uint32_t)((uint64_t)alac->next_packet * fast_stream.alac.frame_length * 1000 / track_rate);
}

static bool open_flac(uint32_t *rate)
{
    int32_t opened = 0;
    on_core1 = core1_start() && core1_call(CORE1_OPEN, file.size, &source, &opened) && opened > 0 &&
               core1_control()->sample_rate <= CORE1_MAX_RATE;
    uint64_t total;
    if (on_core1) {
        const volatile Core1Control *info = core1_control();
        *rate = info->sample_rate;
        track_bits = (uint8_t)info->bits;
        audio_offset = info->audio_offset;
        total = (uint64_t)info->total_high << 32 | info->total_low;
    } else {
        core1_stop();
        FlacStream *flac = &fast_stream.flac;
        if (!flac_open(flac, &source) || flac->channels > 2) {
            return false;
        }
        *rate = flac->sample_rate;
        track_bits = flac->bits;
        audio_offset = flac->audio_offset;
        total = flac->total_samples;
    }
    shift = 32 - track_bits;
    duration_ms = (uint32_t)(total * 1000 / *rate);
    return true;
}

static void seek_flac(uint32_t target)
{
    int32_t result;
    if (on_core1 && core1_waiting) {
        Core1Poll poll;
        while ((poll = core1_poll(&source, &result)) == CORE1_BUSY) {
        }
        core1_waiting = false;
    }
    if (on_core1 && core1_call(CORE1_SEEK, target, &source, &result)) {
        return;
    }
    if (on_core1) {
        on_core1 = false;
        flac_open(&fast_stream.flac, &source);
    }
    flac_seek_bytes(&fast_stream.flac, target);
}

static bool open_track(int track)
{
    const LibraryIndex *index = library_view_index();
    if (index == NULL || memory == NULL || track < 0 || track >= index->track_count) {
        return false;
    }
    core1_stop();
    on_core1 = false;
    core1_waiting = false;
    const IndexTrack *entry = &index->tracks[track];
    file = (FatEntry){.size = entry->size, .first_cluster = entry->first_cluster,
                      .contiguous = entry->contiguous != 0};
    source = (ByteSource){file_read, NULL, file.size};
    uint32_t rate;
    MediaFormat kind = index_track_format(entry);
    if (kind == MEDIA_FLAC) {
        if (!open_flac(&rate)) {
            return false;
        }
    } else if (kind == MEDIA_MP3) {
        Mp3Stream *mp3 = &memory->stream.mp3;
        if (!mp3_open(mp3, &source, &fast_stream.mp3)) {
            return false;
        }
        rate = mp3->sample_rate;
        shift = 32 - mp3->bits;
        track_bits = mp3->bits;
        audio_offset = mp3->audio_offset;
        duration_ms = (uint32_t)entry->seconds * 1000;
    } else if (kind == MEDIA_WAV) {
        WavStream *wav = &memory->stream.wav;
        if (!wav_open(wav, &source)) {
            return false;
        }
        rate = wav->sample_rate;
        track_bits = wav->bits > MAX_OUTPUT_BITS ? MAX_OUTPUT_BITS : wav->bits;
        shift = 32 - track_bits;
        audio_offset = wav->data_offset;
        duration_ms = (uint32_t)((uint64_t)wav_total_frames(wav) * 1000 / rate);
    } else if (kind == MEDIA_M4A) {
        if (!open_m4a(&rate)) {
            return false;
        }
    } else {
        return false;
    }
    if (!dac_supports_rate(rate)) {
        return false;
    }
    format = kind;
    TrackTags *tags = &memory->tags;
    bool tagged = tags_read(&source, tags);
    replay_flags = tagged ? tags->gain_flags : 0;
    replay_track_cb = tags->gain_track_cb;
    replay_album_cb = tags->gain_album_cb;
    replay_factor = replay_gain_for(replay_mode, replay_flags, replay_track_cb, replay_album_cb);
    track_rate = rate;
    eq_configure(&eq, &eq_settings, rate);
    return true;
}

static void reset_decoder_state(void)
{
    pending_offset = 0;
    pending_count = 0;
    decoding_done = false;
    ended = false;
    end_reported = false;
}

static void drain_ring(void)
{
    uint32_t started = millis();
    while (ring.queued > 0 && millis() - started < DRAIN_LIMIT_MS) {
        pcm_ring_update(&ring, read_frame());
    }
}

static void fade_before_jump(void)
{
    if (playing && !paused) {
        silence_ring_ahead();
        delay_ms(ROUTE_SETTLE_MS);
    }
}

bool audio_play_track(int track, uint32_t start_ms)
{
    bool follows = output_up && playing && !paused && decoding_done && pending_count == 0 &&
                   start_ms == 0;
    if (!follows && output_up) {
        fade_before_jump();
    }
    playing = false;
    paused = false;
    if (!open_track(track)) {
        return false;
    }
    reset_decoder_state();
    base_frames = 0;
    bool rate_changed = !output_up || output_rate != track_rate;
    if (rate_changed) {
        if (follows) {
            drain_ring();
        }
        close_output();
        if (!open_output(track_rate)) {
            return false;
        }
    } else if (follows) {
        base_frames = -(int64_t)ring.written_total;
        prefill();
    } else {
        pcm_ring_flush(&ring, read_frame());
        prefill();
    }
    playing = true;
    started_ms = millis();
    last_service_ms = started_ms;
    worst_gap_ms = 0;
    decode_us = 0;
    card_us = 0;
    decoded_frames = 0;
    if (!bluetooth_active) {
        ramp_volume(target_volume);
    }
    if (start_ms > 0) {
        audio_seek_ms(start_ms);
    }
    return true;
}

void audio_set_paused(bool pause)
{
    if (!output_up || pause == paused) {
        return;
    }
    paused = pause;
    last_service_ms = millis();
    if (bluetooth_active) {
        if (pause) {
            silence_ring_ahead();
        }
        return;
    }
    ramp_volume(pause ? DAC_MUTED : target_volume);
}

void audio_seek_ms(uint32_t position_ms)
{
    if (!output_up || memory == NULL || duration_ms == 0) {
        return;
    }
    position_ms = position_ms < duration_ms ? position_ms : duration_ms - 1;
    uint32_t span = format == MEDIA_WAV ? memory->stream.wav.data_bytes : file.size - audio_offset;
    uint32_t target = audio_offset + (uint32_t)((uint64_t)span * position_ms / duration_ms);
    if (format == MEDIA_M4A) {
        position_ms = seek_m4a(position_ms);
    } else if (format == MEDIA_MP3) {
        mp3_seek_bytes(&memory->stream.mp3, target);
    } else if (format == MEDIA_WAV) {
        wav_seek_bytes(&memory->stream.wav, target);
    } else {
        seek_flac(target);
    }
    fade_before_jump();
    reset_decoder_state();
    eq_reset(&eq);
    pcm_ring_flush(&ring, read_frame());
    base_frames = (int64_t)((uint64_t)position_ms * output_rate / 1000);
}

uint32_t audio_position_ms(void)
{
    if (!output_up || output_rate == 0) {
        return 0;
    }
    int64_t frames = base_frames + (int64_t)pcm_ring_consumed(&ring);
    return frames > 0 ? (uint32_t)(frames * 1000 / output_rate) : 0;
}

bool playback_settling(void)
{
    enum { SETTLE_MS = 2000 };
    return playing && millis() - started_ms < SETTLE_MS;
}

bool audio_track_ended(void)
{
    bool result = ended;
    ended = false;
    return result;
}

static void change_bluetooth_gain(uint32_t gain)
{
    uint32_t old_gain = bluetooth_gain;
    bluetooth_gain = gain;
    if (old_gain == 0 || gain == 0) {
        if (gain == 0) {
            silence_ring_ahead();
            pending_count = 0;
        }
        return;
    }
    uint32_t ratio = (uint32_t)(((uint64_t)gain << 16) / old_gain);
    pcm_ring_update(&ring, read_frame());
    pcm_ring_scale(&ring, output_rate / ROUTE_LEAD_DIVISOR, ratio);
    for (int index = pending_offset; index < pending_offset + pending_count; index++) {
        memory->left[index] = (int32_t)(((int64_t)memory->left[index] * ratio) >> 16);
        memory->right[index] = (int32_t)(((int64_t)memory->right[index] * ratio) >> 16);
    }
}

void audio_set_volume(int volume)
{
    volume_level = volume;
    int level = volume * VOLUME_LEVEL_NUMERATOR / VOLUME_LEVEL_DENOMINATOR;
    target_volume = dac_volume_for_level((uint8_t)level);
    if (bluetooth_active) {
        change_bluetooth_gain(pcm_gain_for_level(volume, VOLUME_MAX));
        return;
    }
    if (output_up && !paused && (playing || streaming)) {
        applied_volume = target_volume;
        dac_set_volume_value(target_volume);
    }
}

void audio_tick(uint32_t elapsed_ms)
{
    (void)elapsed_ms;
}

void playback_dropouts(uint32_t *buffer, uint32_t *fifo)
{
    *buffer = buffer_dropouts;
    *fifo = fifo_dropouts;
}

void playback_timing(uint32_t *gap_ms, const char **region, uint32_t *decode_percent,
                     uint32_t *rate, uint32_t *bits)
{
    *rate = output_rate;
    *bits = track_bits;
    *gap_ms = worst_gap_ms;
    *region = worst_region != NULL ? worst_region : "-";
    uint64_t audio_us = output_rate != 0 ? (uint64_t)decoded_frames * 1000000u / output_rate : 0;
    *decode_percent = audio_us != 0 ? (uint32_t)((uint64_t)decode_us * 100u / audio_us) : 0;
    card_percent = audio_us != 0 ? (uint32_t)((uint64_t)card_us * 100u / audio_us) : 0;
    worst_gap_ms = 0;
}

void audio_output(uint32_t *rate, uint32_t *bits)
{
    *rate = output_up ? output_rate : 0;
    *bits = track_bits;
}

void audio_stats(AudioStats *stats)
{
    playback_dropouts(&stats->buffer_dropouts, &stats->fifo_dropouts);
    playback_timing(&stats->gap_ms, &stats->region, &stats->decode_percent, &stats->rate,
                    &stats->bits);
    stats->card_percent = card_percent;
    stats->cpu_mhz = timing_core_mhz();
    stats->core1 = on_core1;
}

void audio_set_high_gain(bool high)
{
    high_gain = high;
    if (output_up) {
        dac_set_gain(high);
    }
}

void audio_set_replay_mode(int mode)
{
    replay_mode = mode;
    replay_factor = replay_gain_for(replay_mode, replay_flags, replay_track_cb, replay_album_cb);
}

void audio_set_eq(const EqSettings *settings)
{
    eq_settings = *settings;
    eq_configure(&eq, &eq_settings, track_rate);
}

bool playback_stream_open(uint32_t rate, uint8_t bits)
{
    core1_stop();
    on_core1 = false;
    playing = false;
    paused = false;
    decoding_done = true;
    pending_count = 0;
    if (memory == NULL || !dac_supports_rate(rate)) {
        return false;
    }
    if (!output_up || output_rate != rate) {
        close_output();
        if (!open_output(rate)) {
            return false;
        }
    } else {
        pcm_ring_flush(&ring, read_frame());
    }
    streaming = true;
    track_rate = rate;
    track_bits = bits;
    shift = 32 - bits;
    eq_configure(&eq, &eq_settings, rate);
    if (!bluetooth_active) {
        ramp_volume(target_volume);
    }
    return true;
}

int32_t *playback_stream_left(void)
{
    return memory->left;
}

int32_t *playback_stream_right(void)
{
    return memory->right;
}

uint32_t playback_stream_queued(void)
{
    return ring.queued;
}

static void write_silence(uint32_t frames)
{
    static const int32_t QUIET[64];
    while (frames > 0) {
        uint32_t step = frames < 64 ? frames : 64;
        if (pcm_ring_write(&ring, QUIET, QUIET, step, 0) < step) {
            return;
        }
        frames -= step;
    }
}

void playback_stream_write(int frames, int correction, uint32_t lead_frames)
{
    if (!streaming || !output_up || frames <= 0) {
        return;
    }
    pcm_ring_update(&ring, read_frame());
    if (ring.queued == 0) {
        write_silence(lead_frames);
    }
    eq_process(&eq, memory->left, memory->right, frames, track_bits);
    if (bluetooth_active) {
        apply_gain(memory->left, memory->right, frames, bluetooth_gain);
    }
    int count = correction < 0 && frames > 1 ? frames - 1 : frames;
    pcm_ring_write(&ring, memory->left, memory->right, (uint32_t)count, shift);
    if (correction > 0) {
        pcm_ring_write(&ring, memory->left + count - 1, memory->right + count - 1, 1, shift);
    }
}

void playback_shutdown(void)
{
    core1_stop();
    on_core1 = false;
    streaming = false;
    playing = false;
    paused = false;
    close_output();
}
