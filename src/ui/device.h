#pragma once

#include "battery.h"

BatteryState device_battery(void);
void device_set_brightness(int level);
const char *device_core1_status(void);
