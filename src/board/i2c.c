#include "i2c.h"

#include "cru.h"
#include "gpio.h"
#include "regs.h"
#include "timing.h"

#define I2C0_BASE 0x40040000u
#define I2C_CON (I2C0_BASE + 0x00u)
#define I2C_CLKDIV (I2C0_BASE + 0x04u)
#define I2C_MRXADDR (I2C0_BASE + 0x08u)
#define I2C_MRXRADDR (I2C0_BASE + 0x0Cu)
#define I2C_MTXCNT (I2C0_BASE + 0x10u)
#define I2C_MRXCNT (I2C0_BASE + 0x14u)
#define I2C_IEN (I2C0_BASE + 0x18u)
#define I2C_IPD (I2C0_BASE + 0x1Cu)
#define I2C_TXDATA (I2C0_BASE + 0x100u)
#define I2C_RXDATA (I2C0_BASE + 0x200u)
#define GRF_PIN_GROUPS (GRF_BASE + 0xBCu)
#define GRF_I2C0_GROUP_A 0x00030000u
#define MRXADDR_VALID 0x01000000u

enum {
    RESET_I2C0 = 0x1A,
    ENABLE = 0x01,
    MODE_RECEIVE = 0x02,
    START = 0x08,
    STOP = 0x10,
    NAK_LAST = 0x20,
    ALL_PENDING = 0x7F,
    TX_DONE = 0x04,
    RX_DONE = 0x08,
    START_DONE = 0x10,
    STOP_DONE = 0x20,
    NAK = 0x40,
    TIMEOUT_MS = 10,
    BUS_KHZ = 100,
    CYCLES_PER_BIT = 8,
    DIVIDER_OFFSET = 2,
    AUTO_INCREMENT = 0x01,
    HEADER_BYTES = 5,
    FRAME_BYTES = 8,
    STAGE_NONE = 0,
    STAGE_START = 1,
    STAGE_SEND = 2,
    STAGE_NAK = 3,
    STAGE_STOP = 4,
    STAGE_RECEIVE = 5
};

static uint8_t last_stage;

uint8_t i2c_last_stage(void)
{
    return last_stage;
}

static uint32_t clock_divider(void)
{
    uint32_t pclk_khz = timing_pclk_hz() / 1000;
    uint32_t per_bit = CYCLES_PER_BIT * BUS_KHZ;
    uint32_t divider = (pclk_khz + per_bit - 1) / per_bit - DIVIDER_OFFSET;
    return divider / 2 + (((divider + 1) / 2) << 16);
}

void i2c_start_bus(void)
{
    gpio_set_function((Pin){2, 10}, 1);
    gpio_set_function((Pin){2, 11}, 1);
    REG(GRF_PIN_GROUPS) = GRF_I2C0_GROUP_A;
    cru_reset(RESET_I2C0, true);
    delay_us(200);
    cru_reset(RESET_I2C0, false);
    REG(I2C_CON) = 0;
    REG(I2C_CLKDIV) = clock_divider();
    last_stage = STAGE_NONE;
}

static bool wait_pending(uint32_t bits, uint8_t stage)
{
    uint32_t start = millis();
    while ((REG(I2C_IPD) & bits) == 0) {
        if (millis() - start >= TIMEOUT_MS) {
            last_stage = last_stage == STAGE_NONE ? stage : last_stage;
            return false;
        }
    }
    return true;
}

static bool begin(uint32_t mode)
{
    REG(I2C_IPD) = ALL_PENDING;
    REG(I2C_CON) = ENABLE | mode | START;
    if (!wait_pending(START_DONE, STAGE_START)) {
        return false;
    }
    REG(I2C_IPD) = START_DONE;
    REG(I2C_CON) = ENABLE | mode;
    return true;
}

static bool end(void)
{
    REG(I2C_IPD) = ALL_PENDING;
    REG(I2C_CON) = ENABLE | STOP;
    bool stopped = wait_pending(STOP_DONE, STAGE_STOP);
    REG(I2C_IPD) = ALL_PENDING;
    REG(I2C_CON) = 0;
    return stopped;
}

static bool send(const uint8_t *bytes, uint32_t count)
{
    if (!begin(0)) {
        end();
        return false;
    }
    for (uint32_t word = 0; word * 4 < count; word++) {
        uint32_t value = 0;
        for (uint32_t byte = 0; byte < 4 && word * 4 + byte < count; byte++) {
            value |= (uint32_t)bytes[word * 4 + byte] << (8 * byte);
        }
        REG(I2C_TXDATA + 4 * word) = value;
    }
    REG(I2C_IPD) = ALL_PENDING;
    REG(I2C_MTXCNT) = count;
    bool sent = wait_pending(TX_DONE | NAK, STAGE_SEND);
    if (sent && (REG(I2C_IPD) & NAK) != 0) {
        last_stage = last_stage == STAGE_NONE ? STAGE_NAK : last_stage;
        sent = false;
    }
    return end() && sent;
}

static void header(uint8_t *frame, uint8_t address, uint32_t map)
{
    frame[0] = address;
    frame[1] = (uint8_t)(map >> 16);
    frame[2] = (uint8_t)(map >> 8);
    frame[3] = (uint8_t)map;
    frame[4] = AUTO_INCREMENT;
}

bool i2c_dac_write(uint8_t address, uint32_t map, uint8_t value)
{
    uint8_t frame[FRAME_BYTES];
    header(frame, address, map);
    frame[HEADER_BYTES] = value;
    return send(frame, HEADER_BYTES + 1);
}

bool i2c_dac_read(uint8_t address, uint32_t map, uint8_t *value)
{
    uint8_t frame[FRAME_BYTES];
    header(frame, address, map);
    if (!send(frame, HEADER_BYTES)) {
        return false;
    }
    REG(I2C_IPD) = ALL_PENDING;
    REG(I2C_IEN) = 0;
    REG(I2C_MRXADDR) = MRXADDR_VALID + address + 1u;
    REG(I2C_MRXRADDR) = 0;
    if (!begin(MODE_RECEIVE)) {
        end();
        return false;
    }
    REG(I2C_IPD) = ALL_PENDING;
    REG(I2C_CON) = REG(I2C_CON) | NAK_LAST;
    REG(I2C_MRXCNT) = 1;
    bool received = wait_pending(RX_DONE, STAGE_RECEIVE);
    *value = (uint8_t)REG(I2C_RXDATA);
    return end() && received;
}
