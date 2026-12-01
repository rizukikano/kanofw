#pragma once

#include <stdbool.h>
#include <stdint.h>

uint32_t covers_memory_needed(void);
void covers_set_memory(void *memory, uint32_t bytes);
void covers_reset(void);
void covers_frame_done(void);
bool covers_wanted(void);
bool covers_service(bool (*keep_going)(void *context), void *context);

typedef struct CoverSurvey {
    int checked;
    int decoded;
    int progressive;
    int png;
    int none;
    int other;
} CoverSurvey;

CoverSurvey covers_survey(int limit);
