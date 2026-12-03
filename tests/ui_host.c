#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "font_file.h"

enum {
    WIDTH = 240,
    HEIGHT = 320,
    STRIP = 32,
    SETTLE_MS = 600,
    TICK_MS = 33
};

static App app;
static uint16_t strips[WIDTH * HEIGHT];
static uint16_t whole[WIDTH * HEIGHT];
static uint32_t now = 1000;

static void advance(uint32_t milliseconds)
{
    for (uint32_t done = 0; done < milliseconds; done += TICK_MS) {
        now += TICK_MS;
        app_tick(&app, now);
    }
}

static void render(uint16_t *pixels, int strip_height)
{
    for (int top = 0; top < HEIGHT; top += strip_height) {
        Canvas canvas = gfx_canvas(pixels + top * WIDTH, WIDTH, top, strip_height);
        app_draw(&app, &canvas);
    }
}

static int shot(const char *directory, const char *name)
{
    render(strips, STRIP);
    render(whole, HEIGHT);
    app_frame_done(&app);
    if (memcmp(strips, whole, sizeof strips) != 0) {
        int first = -1, last = -1, count = 0;
        for (int index = 0; index < WIDTH * HEIGHT; index++) {
            if (strips[index] != whole[index]) {
                first = first < 0 ? index : first;
                last = index;
                count++;
            }
        }
        fprintf(stderr, "%s: strip rendering differs from whole-frame rendering: %d pixels, "
                "first (%d,%d) last (%d,%d)\n", name, count, first % WIDTH, first / WIDTH,
                last % WIDTH, last / WIDTH);
        FILE *dump = fopen("build/diff_strips.raw", "wb");
        fwrite(strips, sizeof strips, 1, dump);
        fclose(dump);
        dump = fopen("build/diff_whole.raw", "wb");
        fwrite(whole, sizeof whole, 1, dump);
        fclose(dump);
        return 5;
    }
    char path[512];
    snprintf(path, sizeof path, "%s/%s.raw", directory, name);
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return 6;
    }
    fwrite(strips, sizeof strips, 1, file);
    fclose(file);
    return 0;
}

static int expect(const char *what, int actual, const char *wanted)
{
    if (actual != atoi(wanted)) {
        fprintf(stderr, "%s is %d, expected %s\n", what, actual, wanted);
        return 7;
    }
    return 0;
}

static int run(const char *directory, const char *token)
{
    if (strncmp(token, "shot:", 5) == 0) {
        return shot(directory, token + 5);
    }
    if (strncmp(token, "t:", 2) == 0) {
        advance((uint32_t)atoi(token + 2));
        return 0;
    }
    if (strncmp(token, "spin:", 5) == 0) {
        app_key(&app, APP_KEY_WHEEL, atoi(token + 5));
        advance(30);
        return 0;
    }
    if (strncmp(token, "volume:", 7) == 0) {
        return expect("volume", app.player.volume, token + 7);
    }
    if (strncmp(token, "row:", 4) == 0) {
        return expect("row", app.views[app.depth - 1].focus, token + 4);
    }
    if (strncmp(token, "position:", 9) == 0) {
        return expect("position (s)", (int)(app.player.position_ms / 1000), token + 9);
    }
    if (strncmp(token, "w:", 2) == 0) {
        app_key(&app, APP_KEY_WHEEL, atoi(token + 2));
    } else if (strncmp(token, "vol:", 4) == 0) {
        app_key(&app, APP_KEY_VOLUME, atoi(token + 4));
    } else if (strncmp(token, "volhold:", 8) == 0) {
        app_key(&app, APP_KEY_VOLUME_HOLD, atoi(token + 8));
    } else if (strcmp(token, "lock") == 0) {
        app_lock(&app);
    } else if (strcmp(token, "ok") == 0) {
        app_key(&app, APP_KEY_SELECT, 0);
    } else if (strcmp(token, "back") == 0) {
        app_key(&app, APP_KEY_BACK, 0);
    } else if (strcmp(token, "hold") == 0) {
        app_key(&app, APP_KEY_HOLD, 0);
    } else {
        fprintf(stderr, "unknown step %s\n", token);
        return 64;
    }
    advance(SETTLE_MS);
    return 0;
}

static bool read_font(void *context, uint32_t offset, void *buffer, uint32_t length)
{
    FILE *file = context;
    return fseek(file, (long)offset, SEEK_SET) == 0 && fread(buffer, 1, length, file) == length;
}

static void open_font(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return;
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    if (!font_file_open(read_font, file, (uint32_t)size)) {
        fprintf(stderr, "font file rejected\n");
        exit(7);
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        return 64;
    }
    app_init(&app, now);
    for (int index = 2; index < argc; index++) {
        if (strncmp(argv[index], "font:", 5) == 0) {
            open_font(argv[index] + 5);
            continue;
        }
        int result = run(argv[1], argv[index]);
        if (result != 0) {
            return result;
        }
    }
    return 0;
}
