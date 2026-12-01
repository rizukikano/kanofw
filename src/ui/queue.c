#include "queue.h"

static uint32_t next_random(Queue *queue)
{
    uint32_t value = queue->seed;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    queue->seed = value;
    return value;
}

static void shuffle_after(Queue *queue, int pinned)
{
    for (int index = queue->count - 1; index > pinned + 1; index--) {
        int other = pinned + 1 + (int)(next_random(queue) % (uint32_t)(index - pinned));
        uint16_t swap = queue->order[index];
        queue->order[index] = queue->order[other];
        queue->order[other] = swap;
    }
}

void queue_init(Queue *queue, uint32_t seed)
{
    queue->count = 0;
    queue->position = 0;
    queue->shuffle = false;
    queue->repeat = REPEAT_OFF;
    queue->seed = seed != 0 ? seed : 0x9E3779B9u;
}

static void move_to_front(Queue *queue, int index)
{
    uint16_t chosen = queue->order[index];
    queue->order[index] = queue->order[0];
    queue->order[0] = chosen;
}

void queue_set(Queue *queue, const uint16_t *tracks, int count, int start, bool shuffle)
{
    count = count > QUEUE_MAX ? QUEUE_MAX : count;
    queue->count = count;
    for (int index = 0; index < count; index++) {
        queue->source[index] = tracks[index];
        queue->order[index] = tracks[index];
    }
    queue->shuffle = shuffle;
    queue->position = 0;
    if (count == 0) {
        return;
    }
    if (start < 0 || start >= count) {
        start = shuffle ? (int)(next_random(queue) % (uint32_t)count) : 0;
    }
    if (shuffle) {
        move_to_front(queue, start);
        shuffle_after(queue, 0);
    } else {
        queue->position = start;
    }
}

int queue_current(const Queue *queue)
{
    return queue->count > 0 ? queue->order[queue->position] : -1;
}

static bool step_forward(Queue *queue, bool wrap)
{
    if (queue->position + 1 < queue->count) {
        queue->position++;
        return true;
    }
    if (wrap && queue->count > 0) {
        queue->position = 0;
        return true;
    }
    return false;
}

bool queue_advance(Queue *queue)
{
    if (queue->repeat == REPEAT_ONE) {
        return queue->count > 0;
    }
    return step_forward(queue, queue->repeat == REPEAT_ALL);
}

bool queue_skip_next(Queue *queue)
{
    return step_forward(queue, queue->repeat != REPEAT_OFF);
}

bool queue_skip_previous(Queue *queue)
{
    if (queue->position > 0) {
        queue->position--;
        return true;
    }
    if (queue->repeat != REPEAT_OFF && queue->count > 0) {
        queue->position = queue->count - 1;
        return true;
    }
    return false;
}

static int index_in_source(const Queue *queue, uint16_t track)
{
    for (int index = 0; index < queue->count; index++) {
        if (queue->source[index] == track) {
            return index;
        }
    }
    return 0;
}

void queue_set_shuffle(Queue *queue, bool shuffle)
{
    if (queue->shuffle == shuffle || queue->count == 0) {
        queue->shuffle = shuffle;
        return;
    }
    uint16_t current = queue->order[queue->position];
    int source_position = index_in_source(queue, current);
    for (int index = 0; index < queue->count; index++) {
        queue->order[index] = queue->source[index];
    }
    queue->shuffle = shuffle;
    if (shuffle) {
        move_to_front(queue, source_position);
        shuffle_after(queue, 0);
        queue->position = 0;
    } else {
        queue->position = source_position;
    }
}

void queue_cycle_repeat(Queue *queue)
{
    queue->repeat = queue->repeat == REPEAT_OFF   ? REPEAT_ALL
                    : queue->repeat == REPEAT_ALL ? REPEAT_ONE
                                                  : REPEAT_OFF;
}

QueueAdd queue_add(Queue *queue, int track)
{
    int next = queue->position + 1;
    if (queue->count == 0) {
        return QUEUE_ADD_FAILED;
    }
    if (next < queue->count && queue->order[next] == track) {
        for (int index = next; index < queue->count - 1; index++) {
            queue->order[index] = queue->order[index + 1];
        }
        queue->order[queue->count - 1] = (uint16_t)track;
        return QUEUE_ADD_LAST;
    }
    if (queue->count >= QUEUE_MAX) {
        return QUEUE_ADD_FAILED;
    }
    for (int index = queue->count; index > next; index--) {
        queue->order[index] = queue->order[index - 1];
    }
    queue->order[next] = (uint16_t)track;
    queue->source[queue->count++] = (uint16_t)track;
    return QUEUE_ADD_NEXT;
}

bool queue_jump(Queue *queue, int position)
{
    if (position < 0 || position >= queue->count) {
        return false;
    }
    queue->position = position;
    return true;
}

bool queue_remove(Queue *queue, int position)
{
    if (position <= queue->position || position >= queue->count) {
        return false;
    }
    uint16_t track = queue->order[position];
    int listed = queue->count - 1;
    while (listed > 0 && queue->source[listed] != track) {
        listed--;
    }
    for (int index = listed; index < queue->count - 1; index++) {
        queue->source[index] = queue->source[index + 1];
    }
    for (int index = position; index < queue->count - 1; index++) {
        queue->order[index] = queue->order[index + 1];
    }
    queue->count--;
    return true;
}
