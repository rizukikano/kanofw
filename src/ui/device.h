#pragma once

#include "battery.h"

BatteryState device_battery(void);
void device_set_brightness(int level);
void device_core1_test(char *text, int capacity);
void device_memory_test(char *text, int capacity);
