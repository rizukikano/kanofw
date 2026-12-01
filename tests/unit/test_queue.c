#include <stdbool.h>

#include "check.h"
#include "queue.h"

static const uint16_t TRACKS[6] = {10, 11, 12, 13, 14, 15};

static Queue started(int start, bool shuffle)
{
    Queue queue;
    queue_init(&queue, 1234);
    queue_set(&queue, TRACKS, 6, start, shuffle);
    return queue;
}

static bool is_permutation(const Queue *queue)
{
    int seen[6] = {0};
    for (int index = 0; index < queue->count; index++) {
        int track = queue->order[index] - 10;
        if (track < 0 || track >= 6 || seen[track]++) {
            return false;
        }
    }
    return queue->count == 6;
}

static void empty_queue_has_no_current_track_and_cannot_move(void)
{
    Queue queue;
    queue_init(&queue, 1);
    queue_set(&queue, TRACKS, 0, 0, false);
    CHECK_EQ(queue_current(&queue), -1);
    CHECK(!queue_advance(&queue));
    CHECK(!queue_skip_next(&queue));
    CHECK(!queue_skip_previous(&queue));
}

static void in_order_starts_at_the_chosen_track_and_stops_at_the_end(void)
{
    Queue queue = started(3, false);
    CHECK_EQ(queue_current(&queue), 13);
    CHECK(queue_advance(&queue));
    CHECK(queue_advance(&queue));
    CHECK_EQ(queue_current(&queue), 15);
    CHECK(!queue_advance(&queue));
    CHECK(!queue_skip_next(&queue));
    CHECK_EQ(queue_current(&queue), 15);
}

static void repeat_all_wraps_both_ways(void)
{
    Queue queue = started(5, false);
    queue_cycle_repeat(&queue);
    CHECK_EQ(queue.repeat, REPEAT_ALL);
    CHECK(queue_advance(&queue));
    CHECK_EQ(queue_current(&queue), 10);
    CHECK(queue_skip_previous(&queue));
    CHECK_EQ(queue_current(&queue), 15);
}

static void repeat_one_replays_on_advance_but_skip_still_moves(void)
{
    Queue queue = started(2, false);
    queue_cycle_repeat(&queue);
    queue_cycle_repeat(&queue);
    CHECK_EQ(queue.repeat, REPEAT_ONE);
    CHECK(queue_advance(&queue));
    CHECK_EQ(queue_current(&queue), 12);
    CHECK(queue_skip_next(&queue));
    CHECK_EQ(queue_current(&queue), 13);
    queue_cycle_repeat(&queue);
    CHECK_EQ(queue.repeat, REPEAT_OFF);
}

static void previous_at_the_start_without_repeat_stays(void)
{
    Queue queue = started(0, false);
    CHECK(!queue_skip_previous(&queue));
    CHECK_EQ(queue_current(&queue), 10);
}

static void shuffle_plays_the_chosen_track_first_then_every_other_once(void)
{
    Queue queue = started(4, true);
    CHECK_EQ(queue_current(&queue), 14);
    CHECK(is_permutation(&queue));
    int played = 1;
    while (queue_advance(&queue)) {
        played++;
    }
    CHECK_EQ(played, 6);
}

static void shuffle_without_a_start_picks_a_random_first_track(void)
{
    Queue queue = started(-1, true);
    CHECK(queue_current(&queue) >= 10 && queue_current(&queue) <= 15);
    CHECK(is_permutation(&queue));
}

static void turning_shuffle_on_keeps_the_current_track_playing(void)
{
    Queue queue = started(2, false);
    queue_set_shuffle(&queue, true);
    CHECK_EQ(queue_current(&queue), 12);
    CHECK_EQ(queue.position, 0);
    CHECK(is_permutation(&queue));
}

static void turning_shuffle_off_returns_to_list_order_at_the_current_track(void)
{
    Queue queue = started(0, true);
    queue_skip_next(&queue);
    queue_skip_next(&queue);
    int current = queue_current(&queue);
    queue_set_shuffle(&queue, false);
    CHECK_EQ(queue_current(&queue), current);
    CHECK_EQ(queue.position, current - 10);
    for (int index = 0; index < 6; index++) {
        CHECK_EQ(queue.order[index], TRACKS[index]);
    }
}

static void same_seed_gives_the_same_shuffle(void)
{
    Queue first = started(-1, true);
    Queue second = started(-1, true);
    for (int index = 0; index < 6; index++) {
        CHECK_EQ(first.order[index], second.order[index]);
    }
}

static void oversized_lists_are_truncated(void)
{
    static uint16_t many[QUEUE_MAX + 20];
    for (int index = 0; index < QUEUE_MAX + 20; index++) {
        many[index] = (uint16_t)index;
    }
    Queue queue;
    queue_init(&queue, 7);
    queue_set(&queue, many, QUEUE_MAX + 20, 3, false);
    CHECK_EQ(queue.count, QUEUE_MAX);
    CHECK_EQ(queue_current(&queue), 3);
}

int main(void)
{
    empty_queue_has_no_current_track_and_cannot_move();
    in_order_starts_at_the_chosen_track_and_stops_at_the_end();
    repeat_all_wraps_both_ways();
    repeat_one_replays_on_advance_but_skip_still_moves();
    previous_at_the_start_without_repeat_stays();
    shuffle_plays_the_chosen_track_first_then_every_other_once();
    shuffle_without_a_start_picks_a_random_first_track();
    turning_shuffle_on_keeps_the_current_track_playing();
    turning_shuffle_off_returns_to_list_order_at_the_current_track();
    same_seed_gives_the_same_shuffle();
    oversized_lists_are_truncated();
    return check_report();
}
