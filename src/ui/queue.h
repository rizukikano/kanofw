#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    QUEUE_MAX = 1024
};

typedef enum RepeatMode {
    REPEAT_OFF,
    REPEAT_ALL,
    REPEAT_ONE
} RepeatMode;

typedef enum QueueAdd {
    QUEUE_ADD_FAILED,
    QUEUE_ADD_NEXT,
    QUEUE_ADD_LAST
} QueueAdd;

typedef struct Queue {
    uint16_t source[QUEUE_MAX];
    uint16_t order[QUEUE_MAX];
    int count;
    int position;
    bool shuffle;
    RepeatMode repeat;
    uint32_t seed;
} Queue;

void queue_init(Queue *queue, uint32_t seed);
void queue_set(Queue *queue, const uint16_t *tracks, int count, int start, bool shuffle);
int queue_current(const Queue *queue);
bool queue_advance(Queue *queue);
bool queue_skip_next(Queue *queue);
bool queue_skip_previous(Queue *queue);
void queue_set_shuffle(Queue *queue, bool shuffle);
void queue_cycle_repeat(Queue *queue);
QueueAdd queue_add(Queue *queue, int track);
bool queue_jump(Queue *queue, int position);
bool queue_remove(Queue *queue, int position);
