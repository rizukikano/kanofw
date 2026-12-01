#include "gpio.h"

#include "regs.h"

enum {
    GRF_MUX_PORT_STRIDE = 0x20,
    GRF_PULL_OFFSET = 0x10,
    PINS_PER_GRF_REGISTER = 8,
    GRF_WRITE_ENABLE_SHIFT = 16
};

static uint32_t port_base(uint8_t port)
{
    static const uint32_t BASES[] = {GPIO0_BASE, GPIO1_BASE, GPIO2_BASE};
    return BASES[port];
}

static uint32_t grf_register(Pin pin, uint32_t offset)
{
    return GRF_BASE + offset + GRF_MUX_PORT_STRIDE * pin.port +
           4u * (uint32_t)(pin.pin / PINS_PER_GRF_REGISTER);
}

static void set_bit(uint32_t address, uint8_t bit, bool value)
{
    uint32_t mask = 1u << bit;
    REG(address) = value ? REG(address) | mask : REG(address) & ~mask;
}

void gpio_set_function(Pin pin, uint32_t function)
{
    uint32_t shift = 2u * (pin.pin % PINS_PER_GRF_REGISTER);
    REG(grf_register(pin, 0)) = ((3u << GRF_WRITE_ENABLE_SHIFT) | (function & 3u)) << shift;
}

void gpio_use_as_gpio(Pin pin)
{
    gpio_set_function(pin, 0);
}

void gpio_set_pull(Pin pin, bool enabled)
{
    uint32_t bit = 1u << (pin.pin % PINS_PER_GRF_REGISTER);
    REG(grf_register(pin, GRF_PULL_OFFSET)) = bit << GRF_WRITE_ENABLE_SHIFT | (enabled ? bit : 0);
}

void gpio_output(Pin pin, bool level)
{
    gpio_use_as_gpio(pin);
    set_bit(port_base(pin.port) + GPIO_DATA, pin.pin, level);
    set_bit(port_base(pin.port) + GPIO_DIRECTION, pin.pin, true);
}

void gpio_input(Pin pin)
{
    gpio_use_as_gpio(pin);
    set_bit(port_base(pin.port) + GPIO_DIRECTION, pin.pin, false);
}

bool gpio_read(Pin pin)
{
    return (REG(port_base(pin.port) + GPIO_LEVEL) >> pin.pin & 1u) != 0;
}
