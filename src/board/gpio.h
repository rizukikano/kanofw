#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct Pin {
    uint8_t port;
    uint8_t pin;
} Pin;

void gpio_output(Pin pin, bool level);
void gpio_input(Pin pin);
bool gpio_read(Pin pin);
void gpio_set_pull(Pin pin, bool enabled);
void gpio_set_function(Pin pin, uint32_t function);
void gpio_use_as_gpio(Pin pin);
