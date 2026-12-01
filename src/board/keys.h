#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct Keys {
    uint16_t adc;
    bool volume_up;
    bool volume_down;
    bool ok;
    bool power;
} Keys;

void keys_init(void);
Keys keys_poll(void);
int keys_take_wheel_steps(void);
bool keys_take_battery_raw(uint16_t *raw);
