#include "dac.h"

#include <stddef.h>

#include "cru.h"
#include "gpio.h"
#include "i2c.h"
#include "regs.h"
#include "timing.h"

#define I2S1_BASE 0x40030000u
#define I2S_TXCR (I2S1_BASE + 0x00u)
#define I2S_RXCR (I2S1_BASE + 0x04u)
#define I2S_CKR (I2S1_BASE + 0x08u)
#define I2S_FIFOLR (I2S1_BASE + 0x0Cu)
#define I2S_DMACR (I2S1_BASE + 0x10u)
#define I2S_INTCR (I2S1_BASE + 0x14u)
#define I2S_INTSR (I2S1_BASE + 0x18u)
#define I2S_XFER (I2S1_BASE + 0x1Cu)
#define I2S_CLR (I2S1_BASE + 0x20u)
#define I2S_TXDR (I2S1_BASE + 0x24u)
#define ACODEC_BASE 0x40090000u
#define ACODEC_MUX_CONTROL (ACODEC_BASE + 0x200u)
#define ACODEC_M4 (ACODEC_BASE + 0x204u)
#define ACODEC_M5 (ACODEC_BASE + 0x208u)
#define ACODEC_M6 (ACODEC_BASE + 0x20Cu)
#define ACODEC_M7 (ACODEC_BASE + 0x210u)
#define ACODEC_MUX_ENABLE (ACODEC_BASE + 0x214u)
#define GRF_PIN_GROUPS (GRF_BASE + 0xBCu)
#define GRF_I2S1_GROUP_A 0x20000000u
#define CRU_ACODEC_SELECT 0x00200020u
#define CRU_I2S_SOURCE 0x80008000u
#define CRU_I2S_DIVIDER 0x007F0004u
#define CRU_I2S_OUTPUT 0x03000000u
#define CRU_I2S_CLOCK 0x10000000u
#define I2S_FORMAT_32_BIT_WORDS 0x401Fu
#define I2S_INTERRUPTS 0x01F00102u
#define I2S_UNDERRUN 0x00000002u
#define I2S_CLEAR_UNDERRUN 0x00000004u
#define I2S_FRAME_BITS 0x3F3Fu

enum {
    DAC_ADDRESS = 0x66,
    GATE_GPIO1 = 0x95,
    RESET_I2S1 = 0x04,
    FIFO_LEVEL_MASK = 0x3F,
    FIFO_FULL_LEVEL = 0x1E,
    BIT_CLOCKS_PER_FRAME = 64,
    VOLUME_TOP = 0x7A,
    VOLUME_STEP_NUMERATOR = 12,
    VOLUME_STEP_DENOMINATOR = 5,
    LEVELS = 50,
    STATUS_NOT_READY = 0x03,
    SERIAL_PORT_BIT = 0x40,
    HEADPHONE_BIT = 0x10
};

typedef struct Write {
    uint32_t map;
    uint8_t value;
} Write;

typedef struct Rate {
    uint32_t rate;
    uint32_t mclk;
    uint8_t acodec[4];
    uint8_t dac_byte;
} Rate;

static const Pin PIN_MUTE = {2, 8};
static const Pin PIN_ENABLE_A = {2, 0};
static const Pin PIN_ENABLE_B = {2, 2};
static const Pin PIN_RESET = {2, 1};
static const Pin PIN_AMP = {1, 4};

static const uint8_t SOC_GATES[] = {0x0E, 0x10, 0x11, 0x12, 0x13, 0x82, 0x83, 0x96};

static const Rate RATES[] = {
    {44100, 11288960, {0x06, 0x24, 0x19, 0x03}, 1},
    {48000, 12288000, {0x00, 0x30, 0x19, 0x0A}, 2},
    {88200, 11288960, {0x06, 0x24, 0x19, 0x03}, 3},
    {96000, 24576000, {0x00, 0x30, 0x19, 0x09}, 4},
    {176400, 22577664, {0x04, 0x49, 0x19, 0x03}, 5},
    {192000, 24576000, {0x00, 0x30, 0x19, 0x09}, 6},
};

static const Write AFTER_STATUS[] = {
    {0x0F0010, 0xE7}, {0x020000, 0xF6}, {0x01000C, 0x04}, {0x040010, 0x01}, {0x040011, 0x00},
    {0x040012, 0x08}, {0x040013, 0x00}, {0x040014, 0x1F}, {0x040015, 0x00}, {0x040016, 0x3F},
    {0x040017, 0x00}, {0x040018, 0x0C}, {0x040019, 0x0A}, {0x050000, 0x00}, {0x050001, 0x00},
};

static const Write BEFORE_MONO[] = {
    {0x090000, 0x02}, {0x090001, DAC_MUTED}, {0x090002, DAC_MUTED}, {0x090003, 0xAC},
    {0x090004, 0x00},
};

static const Write AFTER_MONO[] = {
    {0x080000, 0x10}, {0x0D0000, 0x04}, {0x0D0001, 0x00}, {0x0F0010, 0x87}, {0x0F0011, 0x07},
    {0x010006, 0x04}, {0x01000D, 0x02}, {0x010010, 0x99}, {0x180000, 0x45}, {0x010010, 0x00},
};

static uint8_t device_id;

static bool write_register(uint32_t map, uint8_t value)
{
    return i2c_dac_write(DAC_ADDRESS, map, value);
}

static bool write_all(const Write *writes, size_t count)
{
    for (size_t index = 0; index < count; index++) {
        if (!write_register(writes[index].map, writes[index].value)) {
            return false;
        }
    }
    return true;
}

static bool write_channel_values(void)
{
    return write_register(0x05000A, 0x07) && write_register(0x05000B, 0x0F);
}

static void power_pins(void)
{
    gpio_output(PIN_MUTE, true);
    gpio_output(PIN_ENABLE_A, true);
    gpio_output(PIN_AMP, true);
    gpio_output(PIN_RESET, true);
    gpio_output(PIN_AMP, false);
    gpio_output(PIN_ENABLE_B, true);
    delay_ms(11);
    gpio_output(PIN_RESET, false);
    gpio_output(PIN_AMP, true);
    delay_ms(20);
}

static void start_soc_clocks(void)
{
    for (size_t index = 0; index < sizeof SOC_GATES; index++) {
        cru_gate(SOC_GATES[index], true);
    }
}

static void set_bits(uint32_t address, uint32_t mask, uint32_t bits)
{
    REG(address) = (REG(address) & ~mask) | bits;
}

static void start_acodec(const uint8_t *row)
{
    cru_write(0x10, CRU_ACODEC_SELECT);
    set_bits(ACODEC_MUX_CONTROL, 1u << 2, 0);
    set_bits(ACODEC_MUX_ENABLE, 1u << 2, 1u << 2);
    set_bits(ACODEC_MUX_CONTROL, 3u << 3, 2u << 3);
    REG(ACODEC_M4) = row[0];
    REG(ACODEC_M5) = row[1];
    REG(ACODEC_M6) = row[2];
    set_bits(ACODEC_M7, 0xFu << 4, (uint32_t)row[3] << 4);
    set_bits(ACODEC_MUX_ENABLE, 1u << 0, 0);
    set_bits(ACODEC_MUX_ENABLE, 1u << 2, 0);
    delay_ms(5);
    set_bits(ACODEC_MUX_CONTROL, 1u << 2, 1u << 2);
}

static uint32_t i2s_divider(const Rate *rate)
{
    uint32_t frame_clocks = BIT_CLOCKS_PER_FRAME * rate->rate;
    return (rate->mclk + frame_clocks / 2) / frame_clocks - 1;
}

static void start_i2s(const Rate *rate)
{
    cru_reset(RESET_I2S1, true);
    delay_ms(1);
    cru_reset(RESET_I2S1, false);
    for (uint8_t pin = 0; pin < 4; pin++) {
        gpio_set_function((Pin){1, pin}, 1);
    }
    REG(GRF_PIN_GROUPS) = GRF_I2S1_GROUP_A;
    cru_write(0x20, CRU_I2S_SOURCE);
    cru_write(0x20, CRU_I2S_DIVIDER);
    cru_write(0x20, CRU_I2S_OUTPUT);
    cru_write(0x20, CRU_I2S_CLOCK);
    REG(I2S_XFER) = 0;
    REG(I2S_CLR) = 1;
    delay_ms(2);
    uint32_t start = millis();
    while (REG(I2S_CLR) != 0 && millis() - start < 10) {
    }
    REG(I2S_TXCR) = I2S_FORMAT_32_BIT_WORDS;
    REG(I2S_RXCR) = I2S_FORMAT_32_BIT_WORDS;
    REG(I2S_CKR) = i2s_divider(rate) << 16 | I2S_FRAME_BITS;
    REG(I2S_INTCR) = I2S_INTERRUPTS;
    REG(I2S_XFER) = 1;
}

static bool release_power_bit(uint8_t bit)
{
    uint8_t value = 0;
    delay_us(100);
    return i2c_dac_read(DAC_ADDRESS, 0x020000, &value) &&
           write_register(0x020000, (uint8_t)(value & ~bit));
}

static DacStatus configure(uint8_t rate_byte)
{
    uint8_t status = 0;
    if (!write_register(0x0B0000, 0x1F)) {
        return DAC_NO_REPLY;
    }
    delay_ms(80);
    gpio_output(PIN_AMP, true);
    if (!write_register(0x020052, 0x02) || !i2c_dac_read(DAC_ADDRESS, 0x0F0000, &status)) {
        return DAC_NO_REPLY;
    }
    if ((status & STATUS_NOT_READY) == STATUS_NOT_READY) {
        return DAC_NOT_READY;
    }
    if (!write_all(AFTER_STATUS, sizeof AFTER_STATUS / sizeof AFTER_STATUS[0]) ||
        !write_channel_values() ||
        !write_all(BEFORE_MONO, sizeof BEFORE_MONO / sizeof BEFORE_MONO[0]) ||
        !write_register(0x0B0000, 0x1F)) {
        return DAC_CONFIG_FAILED;
    }
    delay_ms(80);
    if (!write_all(AFTER_MONO, sizeof AFTER_MONO / sizeof AFTER_MONO[0]) ||
        !release_power_bit(SERIAL_PORT_BIT) || !write_register(0x010010, 0x99) ||
        !write_register(0x080032, 0x20) || !release_power_bit(HEADPHONE_BIT)) {
        return DAC_CONFIG_FAILED;
    }
    delay_ms(10);
    if (!write_register(0x080032, 0x00) || !write_register(0x010010, 0x00) ||
        !write_register(0x01000B, rate_byte)) {
        return DAC_CONFIG_FAILED;
    }
    delay_ms(10);
    return DAC_OK;
}

bool dac_supports_rate(uint32_t sample_rate)
{
    for (size_t index = 0; index < sizeof RATES / sizeof RATES[0]; index++) {
        if (RATES[index].rate == sample_rate) {
            return true;
        }
    }
    return false;
}

DacStatus dac_start(uint32_t sample_rate)
{
    const Rate *rate = NULL;
    for (size_t index = 0; index < sizeof RATES / sizeof RATES[0]; index++) {
        rate = RATES[index].rate == sample_rate ? &RATES[index] : rate;
    }
    if (rate == NULL) {
        return DAC_CONFIG_FAILED;
    }
    cru_gate(GATE_GPIO1, true);
    power_pins();
    start_soc_clocks();
    i2c_start_bus();
    device_id = 0xFF;
    if (!i2c_dac_read(DAC_ADDRESS, 0x010000, &device_id)) {
        dac_stop();
        return DAC_NO_REPLY;
    }
    start_acodec(rate->acodec);
    start_i2s(rate);
    DacStatus status = configure(rate->dac_byte);
    if (status != DAC_OK) {
        dac_stop();
    }
    return status;
}

void dac_stop(void)
{
    gpio_output(PIN_MUTE, true);
    gpio_output(PIN_ENABLE_A, true);
    write_register(0x090001, DAC_MUTED);
    write_register(0x090002, DAC_MUTED);
    write_register(0x020000, 0x10);
    delay_ms(5);
    write_register(0x0B0000, 0x00);
    delay_ms(10);
    gpio_output(PIN_AMP, false);
    gpio_output(PIN_RESET, true);
    gpio_output(PIN_ENABLE_B, false);
    REG(I2S_XFER) = 0;
    REG(I2S_DMACR) = 0;
    cru_reset(RESET_I2S1, true);
}

void dac_output_on(void)
{
    gpio_output(PIN_ENABLE_A, true);
    gpio_output(PIN_MUTE, false);
    gpio_output(PIN_AMP, true);
    write_channel_values();
    dac_set_volume_value(DAC_MUTED);
    delay_ms(10);
}

void dac_set_volume_value(uint8_t value)
{
    write_register(0x090001, value);
    write_register(0x090002, value);
}

void dac_set_gain(bool high)
{
    write_register(0x080000, high ? 0x31 : 0x10);
}

uint8_t dac_volume_for_level(uint8_t level)
{
    if (level == 0) {
        return DAC_MUTED;
    }
    uint32_t capped = level < LEVELS ? level : LEVELS;
    return (uint8_t)(VOLUME_TOP - VOLUME_STEP_NUMERATOR * capped / VOLUME_STEP_DENOMINATOR);
}

uint8_t dac_device_id(void)
{
    return device_id;
}

bool i2s_fifo_has_room(void)
{
    return (REG(I2S_FIFOLR) & FIFO_LEVEL_MASK) < FIFO_FULL_LEVEL;
}

void i2s_push(uint32_t word)
{
    REG(I2S_TXDR) = word;
}

void i2s_start_dma(void)
{
    REG(I2S_DMACR) = 0x00000110u;
    REG(I2S_XFER) = 1;
}

void i2s_stop_dma(void)
{
    REG(I2S_XFER) = 0;
    REG(I2S_DMACR) = 0;
}

bool i2s_take_underrun(void)
{
    if ((REG(I2S_INTSR) & I2S_UNDERRUN) == 0) {
        return false;
    }
    REG(I2S_INTCR) = I2S_INTERRUPTS | I2S_CLEAR_UNDERRUN;
    return true;
}

void dac_route_bluetooth(bool to_module)
{
    gpio_output(PIN_RESET, to_module);
}
