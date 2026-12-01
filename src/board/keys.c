#include "keys.h"

#include "gpio.h"
#include "regs.h"
#include "timing.h"

#define ADC_RESULT_MASK 0x3FFu
#define ADC_CHANNEL_MASK 0x7u
#define ADC_KEY_CHANNEL 1u
#define ADC_BATTERY_CHANNEL 0u
#define ADC_POWER_ON (1u << 3)
#define ADC_START (1u << 4)
#define ADC_INTERRUPT_STATUS (1u << 6)

enum {
    VOLUME_UP_LOW = 0,
    VOLUME_UP_HIGH = 50,
    VOLUME_DOWN_LOW = 80,
    VOLUME_DOWN_HIGH = 180,
    POLLS_PER_BATTERY_READING = 64,
    BATTERY_SETTLE_MS = 2
};

static const Pin POWER_KEY = {2, 5};
static const Pin OK_KEY = {2, 14};
static const Pin WHEEL_A = {2, 12};
static const Pin WHEEL_B = {2, 13};

static const int8_t WHEEL_STEP[16] = {0, 1, -1, 0, -1, 0, 0, 1, 1, 0, 0, -1, 0, -1, 1, 0};

static uint8_t wheel_state;
static int wheel_steps;
static uint32_t polls;
static bool battery_turn;
static bool battery_fresh;
static uint16_t battery_raw;
static uint16_t key_reading;
static uint32_t battery_started_ms;

static void start_conversion(uint32_t channel)
{
    uint32_t control = REG(SARADC_CONTROL) & ~ADC_START;
    REG(SARADC_CONTROL) = control;
    control &= ~(ADC_CHANNEL_MASK | ADC_INTERRUPT_STATUS);
    REG(SARADC_CONTROL) = control | channel | ADC_POWER_ON | ADC_START;
}

static uint8_t read_wheel_state(void)
{
    return (uint8_t)((gpio_read(WHEEL_A) ? 2u : 0u) | (gpio_read(WHEEL_B) ? 1u : 0u));
}

static void track_wheel(void)
{
    uint8_t state = read_wheel_state();
    wheel_steps += WHEEL_STEP[(wheel_state << 2) | state];
    wheel_state = state;
}

static bool in_band(uint16_t reading, uint16_t low, uint16_t high)
{
    return reading >= low && reading <= high;
}

void keys_init(void)
{
    gpio_input(POWER_KEY);
    gpio_set_pull(POWER_KEY, false);
    gpio_input(OK_KEY);
    gpio_input(WHEEL_A);
    gpio_input(WHEEL_B);
    wheel_state = read_wheel_state();
    key_reading = 0x3FF;
    start_conversion(ADC_KEY_CHANNEL);
}

Keys keys_poll(void)
{
    track_wheel();
    uint16_t reading = key_reading;
    bool waiting = battery_turn && millis() - battery_started_ms < BATTERY_SETTLE_MS;
    if (!waiting) {
        uint16_t result = (uint16_t)(REG(SARADC_RESULT) & ADC_RESULT_MASK);
        if (battery_turn) {
            battery_raw = result;
            battery_fresh = true;
        } else {
            key_reading = result;
            reading = result;
        }
        polls++;
        battery_turn = polls % POLLS_PER_BATTERY_READING == 0;
        if (battery_turn) {
            battery_started_ms = millis();
        }
        start_conversion(battery_turn ? ADC_BATTERY_CHANNEL : ADC_KEY_CHANNEL);
    }
    return (Keys){
        .adc = reading,
        .volume_up = in_band(reading, VOLUME_UP_LOW, VOLUME_UP_HIGH),
        .volume_down = in_band(reading, VOLUME_DOWN_LOW, VOLUME_DOWN_HIGH),
        .ok = !gpio_read(OK_KEY),
        .power = gpio_read(POWER_KEY),
    };
}

int keys_take_wheel_steps(void)
{
    track_wheel();
    int steps = wheel_steps;
    wheel_steps = 0;
    return steps;
}

bool keys_take_battery_raw(uint16_t *raw)
{
    if (!battery_fresh) {
        return false;
    }
    battery_fresh = false;
    *raw = battery_raw;
    return true;
}
