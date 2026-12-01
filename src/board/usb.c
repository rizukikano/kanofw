#include "usb.h"

#include <stddef.h>

#include "cru.h"
#include "regs.h"
#include "timing.h"
#include "usb_device.h"

#define USB_BASE 0x60080000u
#define GOTGINT 0x004u
#define GAHBCFG 0x008u
#define GRSTCTL 0x010u
#define GINTSTS 0x014u
#define GINTMSK 0x018u
#define GRXSTSP 0x020u
#define GRXFSIZ 0x024u
#define GNPTXFSIZ 0x028u
#define GNPTXSTS 0x02Cu
#define GHWCFG3 0x04Cu
#define GHWCFG4 0x050u
#define DIEPTXF1 0x104u
#define DCFG 0x800u
#define DCTL 0x804u
#define DIEPMSK 0x810u
#define DOEPMSK 0x814u
#define DAINT 0x818u
#define DAINTMSK 0x81Cu
#define PCGCCTL 0xE00u

#define GRSTCTL_SOFT_RESET (1u << 0)
#define GRSTCTL_RX_FLUSH (1u << 4)
#define GRSTCTL_TX_FLUSH (1u << 5)
#define GRSTCTL_FLUSH_ALL_TX 0x420u
#define GRSTCTL_AFTER_FLUSH 0x8u
#define GRSTCTL_AHB_IDLE (1u << 31)
#define GAHBCFG_TX_EMPTY_LEVEL (1u << 7)
#define GINT_RX_LEVEL (1u << 4)
#define GINT_USB_RESET (1u << 12)
#define GINT_ENUMERATION_DONE (1u << 13)
#define GINT_IN_ENDPOINT (1u << 18)
#define GINT_OUT_ENDPOINT (1u << 19)
#define GINT_INCOMPLETE_ISO_OUT (1u << 21)
#define DSTS 0x808u
#define DSTS_ODD_FRAME (1u << 8)
#define EP_SET_EVEN_FRAME (1u << 28)
#define EP_SET_ODD_FRAME (1u << 29)
#define EP_ODD_FRAME (1u << 16)
#define EP_ISO_ACTIVE 0x00048000u
#define EP_MAX_PACKET_MASK 0x7FFu
#define GINTMSK_VALUE 0xC00C3C10u
#define DCFG_CLEARED_BITS 0x7F3u
#define DCFG_FULL_SPEED 0x1u
#define DCFG_ADDRESS_SHIFT 4
#define DCFG_ADDRESS_MASK (0x7Fu << DCFG_ADDRESS_SHIFT)
#define DCTL_SOFT_DISCONNECT (1u << 1)
#define DCTL_CLEAR_GLOBAL_IN_NAK (1u << 8)
#define EP_ENABLE (1u << 31)
#define EP_CLEAR_NAK (1u << 26)
#define EP_SET_DATA0 (1u << 28)
#define EP_STALL (1u << 21)
#define EP_TX_FIFO_SHIFT 22
#define EP_IDLE_CONTROL 0x48000000u
#define EP_BULK_ACTIVE 0x18088000u
#define EP_INT_TRANSFER_DONE (1u << 0)
#define EP_INT_SETUP (1u << 3)
#define EP_INT_ALL 0xFFFFu
#define EP0_OUT_SETUP_SIZE 0x60080040u
#define ONE_PACKET (1u << 19)
#define DIEPMSK_VALUE 0x2Fu
#define DOEPMSK_VALUE 0x0Fu
#define DAINT_EP0 0x00010001u
#define DAINT_EP1 0x00020002u
#define RX_ENDPOINT_MASK 0xFu
#define RX_COUNT_SHIFT 4
#define RX_COUNT_MASK 0x7FFu
#define RX_TYPE_SHIFT 17
#define RX_TYPE_MASK 0xFu
#define HWCFG3_DEPTH_SHIFT 16
#define HWCFG4_DEDICATED_FIFOS (1u << 25)
#define SHARED_RX_SIZE 0x120u
#define SHARED_TX_SIZE 0x01000120u
#define DEDICATED_TX0_SIZE 0x00200120u
#define DEDICATED_TX1_SIZE 0x01000140u
#define SHARED_MINIMUM_DEPTH 0x220u
#define DEDICATED_MINIMUM_DEPTH 0x240u
#define TX_SPACE_MASK 0xFFFFu
#define TX_QUEUE_MASK 0x00FF0000u
#define GRF_VBUS_STATUS (GRF_BASE + 0xE8u)
#define GRF_VBUS_PRESENT (1u << 1)
#define INT_ALL 0xFFFFFFFFu

enum {
    GATE_USB_A = 0x07,
    GATE_USB_B = 0x6A,
    RESET_USB_A = 0x00,
    RESET_USB_B = 0x01,
    RESET_USB_C = 0x02,
    PACKET_OUT_DATA = 2,
    PACKET_SETUP_DATA = 6,
    BULK = 1,
    PACKET_WORDS = USB_PACKET / 4,
    AUDIO_WORDS = (USB_AUDIO_MAX_PACKET + 3) / 4,
    RESET_TIMEOUT_MS = 100,
    SPACE_TIMEOUT_MS = 100,
    PHY_SETTLE_US = 5,
    PHY_READY_MS = 10,
    CLOCK_GATE_MS = 10,
    DISCONNECT_HOLD_MS = 150
};

typedef struct GrfWrite {
    uint32_t offset;
    uint32_t value;
} GrfWrite;

static const GrfWrite PHY_ON_FIRST[] = {
    {0xB8, 0x00010000}, {0xB4, 0x000E0002}, {0x98, 0x00040004}, {0xB4, 0x00010000}};
static const GrfWrite PHY_ON_SECOND[] = {
    {0x88, 0x0C000C00}, {0x84, 0x1FE00003}, {0x8C, 0x001C0014}, {0x80, 0x00070004}};
static const GrfWrite PHY_OFF[] = {
    {0xB4, 0x00010001}, {0xB4, 0x000E0004}, {0xB8, 0x00010001}, {0x98, 0x00040000}};

static Msc msc;
static uint32_t setup_words[2];
static uint32_t packet_words[AUDIO_WORDS];
static UsbAudio audio;
static UsbAudioSink audio_sink;
static uint32_t in_words[PACKET_WORDS];
static bool setup_pending;
static bool configured;
static bool in_busy;
static bool dedicated_fifos;
static bool running;
static UsbTrace trace;

static uint32_t usb_read(uint32_t offset)
{
    return REG(USB_BASE + offset);
}

static void usb_write(uint32_t offset, uint32_t value)
{
    REG(USB_BASE + offset) = value;
}

static void set_bits(uint32_t offset, uint32_t bits)
{
    usb_write(offset, usb_read(offset) | bits);
}

static uint32_t in_control(uint32_t endpoint)
{
    return 0x900u + 0x20u * endpoint;
}

static uint32_t out_control(uint32_t endpoint)
{
    return 0xB00u + 0x20u * endpoint;
}

static uint32_t fifo(uint32_t endpoint)
{
    return 0x1000u + 0x1000u * endpoint;
}

static void write_grf(const GrfWrite *writes, size_t count)
{
    for (size_t index = 0; index < count; index++) {
        REG(GRF_BASE + writes[index].offset) = writes[index].value;
    }
}

static bool wait_clear(uint32_t offset, uint32_t bits, uint32_t timeout_ms)
{
    uint32_t start = millis();
    while ((usb_read(offset) & bits) != 0) {
        if (millis() - start > timeout_ms) {
            return false;
        }
    }
    return true;
}

bool usb_cable_present(void)
{
    return (REG(GRF_VBUS_STATUS) & GRF_VBUS_PRESENT) != 0;
}

static void power_up(void)
{
    cru_gate(GATE_USB_A, true);
    cru_gate(GATE_USB_B, true);
    cru_reset(RESET_USB_B, false);
    cru_reset(RESET_USB_C, false);
    cru_reset(RESET_USB_A, false);
    delay_us(PHY_SETTLE_US);
    write_grf(PHY_ON_FIRST, sizeof PHY_ON_FIRST / sizeof PHY_ON_FIRST[0]);
    delay_ms(PHY_READY_MS);
    write_grf(PHY_ON_SECOND, sizeof PHY_ON_SECOND / sizeof PHY_ON_SECOND[0]);
}

static void power_down(void)
{
    set_bits(DCTL, DCTL_SOFT_DISCONNECT);
    delay_ms(DISCONNECT_HOLD_MS);
    write_grf(PHY_OFF, sizeof PHY_OFF / sizeof PHY_OFF[0]);
    cru_reset(RESET_USB_B, true);
    cru_reset(RESET_USB_C, true);
    cru_reset(RESET_USB_A, true);
    cru_gate(GATE_USB_A, false);
    cru_gate(GATE_USB_B, false);
}

static bool flush_fifos(void)
{
    usb_write(GRSTCTL, GRSTCTL_FLUSH_ALL_TX);
    bool ok = wait_clear(GRSTCTL, GRSTCTL_TX_FLUSH, RESET_TIMEOUT_MS);
    usb_write(GRSTCTL, GRSTCTL_RX_FLUSH);
    ok = wait_clear(GRSTCTL, GRSTCTL_RX_FLUSH, RESET_TIMEOUT_MS) && ok;
    usb_write(GRSTCTL, GRSTCTL_AFTER_FLUSH);
    return ok;
}

static bool reset_core(void)
{
    set_bits(DCTL, DCTL_SOFT_DISCONNECT);
    uint32_t start = millis();
    while ((usb_read(GRSTCTL) & GRSTCTL_AHB_IDLE) == 0) {
        if (millis() - start > RESET_TIMEOUT_MS) {
            return false;
        }
    }
    usb_write(GRSTCTL, GRSTCTL_SOFT_RESET);
    if (!wait_clear(GRSTCTL, GRSTCTL_SOFT_RESET, RESET_TIMEOUT_MS)) {
        return false;
    }
    usb_write(PCGCCTL, 0xF);
    delay_ms(CLOCK_GATE_MS);
    usb_write(PCGCCTL, 0);
    set_bits(GAHBCFG, GAHBCFG_TX_EMPTY_LEVEL);
    usb_write(DCFG, (usb_read(DCFG) & ~DCFG_CLEARED_BITS) | DCFG_FULL_SPEED);
    uint32_t depth = usb_read(GHWCFG3) >> HWCFG3_DEPTH_SHIFT;
    dedicated_fifos = (usb_read(GHWCFG4) & HWCFG4_DEDICATED_FIFOS) != 0;
    if (dedicated_fifos && depth >= DEDICATED_MINIMUM_DEPTH) {
        usb_write(GRXFSIZ, SHARED_RX_SIZE);
        usb_write(GNPTXFSIZ, DEDICATED_TX0_SIZE);
        usb_write(DIEPTXF1, DEDICATED_TX1_SIZE);
    } else if (!dedicated_fifos && depth >= SHARED_MINIMUM_DEPTH) {
        usb_write(GRXFSIZ, SHARED_RX_SIZE);
        usb_write(GNPTXFSIZ, SHARED_TX_SIZE);
    }
    return flush_fifos();
}

static void reset_endpoint_zero(void)
{
    usb_write(in_control(0), EP_IDLE_CONTROL);
    usb_write(out_control(0), EP_IDLE_CONTROL);
    usb_write(in_control(0) + 0x10u, 0);
    usb_write(out_control(0) + 0x10u, 0);
    usb_write(in_control(0) + 0x08u, EP_INT_ALL);
    usb_write(out_control(0) + 0x08u, EP_INT_ALL);
    usb_write(DIEPMSK, DIEPMSK_VALUE);
    usb_write(DOEPMSK, DOEPMSK_VALUE);
    usb_write(DAINT, INT_ALL);
    usb_write(DAINTMSK, DAINT_EP0);
    usb_write(GINTSTS, INT_ALL);
    usb_write(GOTGINT, INT_ALL);
    usb_write(GINTMSK, GINTMSK_VALUE);
}

static void arm_setup(void)
{
    usb_write(out_control(0) + 0x10u, EP0_OUT_SETUP_SIZE);
    set_bits(out_control(0), EP_ENABLE | EP_CLEAR_NAK);
}

static void arm_bulk_out(void)
{
    usb_write(out_control(BULK) + 0x10u, ONE_PACKET | USB_PACKET);
    set_bits(out_control(BULK), EP_ENABLE | EP_CLEAR_NAK);
}

static uint32_t tx_space(uint32_t endpoint)
{
    if (dedicated_fifos) {
        return usb_read(in_control(endpoint) + 0x18u) & TX_SPACE_MASK;
    }
    uint32_t status = usb_read(GNPTXSTS);
    return (status & TX_QUEUE_MASK) != 0 ? status & TX_SPACE_MASK : 0;
}

static bool send(uint32_t endpoint, const uint8_t *bytes, uint32_t length)
{
    uint32_t words = (length + 3) / 4;
    uint32_t start = millis();
    bool space_unreported = dedicated_fifos && endpoint == 0;
    while (!space_unreported && tx_space(endpoint) < words) {
        if (millis() - start > SPACE_TIMEOUT_MS) {
            return false;
        }
    }
    usb_write(in_control(endpoint) + 0x10u, ONE_PACKET | length);
    set_bits(in_control(endpoint), EP_ENABLE | EP_CLEAR_NAK);
    for (uint32_t word = 0; word < words; word++) {
        uint32_t value = 0;
        for (uint32_t byte = 0; byte < 4 && word * 4 + byte < length; byte++) {
            value |= (uint32_t)bytes[word * 4 + byte] << (8 * byte);
        }
        usb_write(fifo(endpoint), value);
    }
    return true;
}

static void send_control(const uint8_t *bytes, uint32_t length)
{
    uint32_t sent = 0;
    while (length - sent > USB_PACKET) {
        if (!send(0, bytes + sent, USB_PACKET) ||
            !wait_clear(in_control(0), EP_ENABLE, SPACE_TIMEOUT_MS)) {
            return;
        }
        sent += USB_PACKET;
    }
    send(0, bytes + sent, length - sent);
}

static uint32_t next_frame_parity(void)
{
    return (usb_read(DSTS) & DSTS_ODD_FRAME) != 0 ? EP_SET_EVEN_FRAME : EP_SET_ODD_FRAME;
}

static void arm_audio_out(void)
{
    uint32_t control = usb_read(out_control(BULK)) & ~EP_MAX_PACKET_MASK;
    usb_write(out_control(BULK) + 0x10u, ONE_PACKET | USB_AUDIO_MAX_PACKET);
    usb_write(out_control(BULK),
              control | USB_AUDIO_MAX_PACKET | EP_ENABLE | EP_CLEAR_NAK | next_frame_parity());
}

static void start_audio_stream(void)
{
    UsbAudioFormat format;
    if (usb_audio_format(&audio, &format) && (usb_read(out_control(BULK)) & EP_ENABLE) == 0) {
        arm_audio_out();
    }
}

static void activate_audio(void)
{
    usb_write(out_control(BULK), USB_AUDIO_MAX_PACKET | EP_ISO_ACTIVE);
    set_bits(DAINTMSK, DAINT_EP1);
    set_bits(GINTMSK, GINT_INCOMPLETE_ISO_OUT);
}

static void retry_missed_audio_frame(void)
{
    uint32_t control = usb_read(out_control(BULK));
    bool odd_now = (usb_read(DSTS) & DSTS_ODD_FRAME) != 0;
    bool armed_for_now = ((control & EP_ODD_FRAME) != 0) == odd_now;
    if ((control & EP_ENABLE) != 0 && armed_for_now) {
        usb_write(out_control(BULK), control | next_frame_parity());
    }
    usb_write(GINTSTS, GINT_INCOMPLETE_ISO_OUT);
}

static void activate_bulk(void)
{
    uint32_t tx_fifo = dedicated_fifos ? 1u << EP_TX_FIFO_SHIFT : 0;
    usb_write(in_control(BULK), USB_PACKET | tx_fifo | EP_BULK_ACTIVE);
    usb_write(out_control(BULK), USB_PACKET | EP_BULK_ACTIVE);
    set_bits(DAINTMSK, DAINT_EP1);
    set_bits(DCTL, DCTL_CLEAR_GLOBAL_IN_NAK);
    in_busy = false;
    arm_bulk_out();
}

static void clear_halt(uint16_t endpoint)
{
    uint32_t number = endpoint & 0x0Fu;
    uint32_t control = (endpoint & 0x80u) != 0 ? in_control(number) : out_control(number);
    usb_write(control, (usb_read(control) & ~EP_STALL) | EP_SET_DATA0);
    trace.halts_cleared++;
    msc_halt_cleared(&msc, (uint8_t)endpoint);
}

static void apply(UsbReply reply)
{
    switch (reply.action) {
    case USB_ACTION_SET_ADDRESS:
        usb_write(DCFG, (usb_read(DCFG) & ~DCFG_ADDRESS_MASK) |
                            ((uint32_t)reply.value << DCFG_ADDRESS_SHIFT));
        break;
    case USB_ACTION_CONFIGURE:
        configured = reply.value == 1;
        if (configured && audio_sink != NULL) {
            activate_audio();
        } else if (configured) {
            activate_bulk();
        }
        break;
    case USB_ACTION_STREAM:
        start_audio_stream();
        break;
    case USB_ACTION_CLEAR_HALT:
        clear_halt(reply.value);
        break;
    case USB_ACTION_MSC_RESET:
        msc_reset(&msc);
        in_busy = false;
        break;
    case USB_ACTION_NONE:
        break;
    }
}

static void process_setup(void)
{
    UsbSetup setup = usb_setup_parse((const uint8_t *)setup_words);
    trace.setups++;
    trace.last_request = setup.request;
    UsbReply reply = audio_sink != NULL ? usb_audio_setup(&audio, setup) : usb_device_setup(setup);
    setup_pending = false;
    apply(reply);
    if (reply.kind == USB_REPLY_STALL) {
        set_bits(in_control(0), EP_STALL);
        set_bits(out_control(0), EP_STALL);
    } else if (reply.kind == USB_REPLY_DATA) {
        send_control(reply.data, reply.length);
    } else {
        send(0, NULL, 0);
    }
}

static void read_fifo(uint32_t *words, uint32_t capacity, uint32_t bytes)
{
    for (uint32_t index = 0; index < (bytes + 3) / 4; index++) {
        uint32_t value = usb_read(fifo(0));
        if (index < capacity) {
            words[index] = value;
        }
    }
}

static void handle_reset(void)
{
    usb_write(DCFG, usb_read(DCFG) & ~DCFG_ADDRESS_MASK);
    for (uint32_t endpoint = 0; endpoint < 4; endpoint++) {
        usb_write(in_control(endpoint) + 0x08u, EP_INT_ALL);
        usb_write(out_control(endpoint) + 0x08u, EP_INT_ALL);
        if (endpoint > 0 && (usb_read(in_control(endpoint)) & EP_ENABLE) != 0) {
            usb_write(in_control(endpoint), EP_IDLE_CONTROL);
        }
        if (endpoint > 0 && (usb_read(out_control(endpoint)) & EP_ENABLE) != 0) {
            usb_write(out_control(endpoint), EP_IDLE_CONTROL);
        }
    }
    flush_fifos();
    trace.resets++;
    configured = false;
    in_busy = false;
    msc_reset(&msc);
    usb_audio_reset(&audio);
    arm_setup();
    usb_write(GINTSTS, GINT_USB_RESET);
}

static void handle_receive(void)
{
    uint32_t status = usb_read(GRXSTSP);
    uint32_t endpoint = status & RX_ENDPOINT_MASK;
    uint32_t count = (status >> RX_COUNT_SHIFT) & RX_COUNT_MASK;
    uint32_t type = (status >> RX_TYPE_SHIFT) & RX_TYPE_MASK;
    if (type == PACKET_SETUP_DATA) {
        read_fifo(setup_words, 2, count);
        setup_pending = true;
    } else if (type == PACKET_OUT_DATA) {
        read_fifo(packet_words, AUDIO_WORDS, count);
        const uint8_t *bytes = (const uint8_t *)packet_words;
        UsbAudioFormat format;
        if (audio_sink != NULL) {
            if (endpoint == BULK && count <= USB_AUDIO_MAX_PACKET && usb_audio_format(&audio, &format)) {
                audio_sink(format, bytes, count);
            }
            return;
        }
        uint32_t length = count < USB_PACKET ? count : USB_PACKET;
        if (endpoint == BULK && length == 31 && bytes[0] == 'U' && bytes[1] == 'S') {
            trace.commands++;
            trace.last_opcode = bytes[15];
        }
        if (endpoint == BULK && length > 0) {
            msc_receive(&msc, (const uint8_t *)packet_words, length);
        }
    }
}

static void handle_out_endpoints(void)
{
    uint32_t pending = usb_read(DAINT);
    if ((pending & (1u << 16)) != 0) {
        uint32_t events = usb_read(out_control(0) + 0x08u);
        usb_write(out_control(0) + 0x08u, events);
        if ((events & EP_INT_SETUP) != 0 && setup_pending) {
            process_setup();
        }
        arm_setup();
    }
    if ((pending & (1u << (16 + BULK))) != 0) {
        uint32_t events = usb_read(out_control(BULK) + 0x08u);
        usb_write(out_control(BULK) + 0x08u, events);
        if ((events & EP_INT_TRANSFER_DONE) != 0 && audio_sink != NULL) {
            start_audio_stream();
        } else if ((events & EP_INT_TRANSFER_DONE) != 0) {
            arm_bulk_out();
        }
    }
}

static void handle_in_endpoints(void)
{
    uint32_t pending = usb_read(DAINT);
    if ((pending & 1u) != 0) {
        usb_write(in_control(0) + 0x08u, usb_read(in_control(0) + 0x08u));
    }
    if ((pending & (1u << BULK)) != 0) {
        uint32_t events = usb_read(in_control(BULK) + 0x08u);
        usb_write(in_control(BULK) + 0x08u, events);
        if ((events & EP_INT_TRANSFER_DONE) != 0) {
            in_busy = false;
        }
    }
}

static void pump_bulk_in(void)
{
    if (!configured || in_busy || audio_sink != NULL) {
        return;
    }
    if (msc_take_stall_in(&msc)) {
        trace.stalls++;
        set_bits(in_control(BULK), EP_STALL);
        return;
    }
    uint32_t length = 0;
    if (msc_next_in(&msc, (uint8_t *)in_words, USB_PACKET, &length)) {
        in_busy = send(BULK, (const uint8_t *)in_words, length);
        trace.in_packets++;
        if (length == 13 && in_words[0] == 0x53425355u) {
            trace.last_status = ((const uint8_t *)in_words)[12];
        }
    }
}

static bool connect(void);

bool usb_start_audio(UsbAudioSink sink)
{
    audio_sink = sink;
    usb_audio_reset(&audio);
    msc_init(&msc, (MscDisk){0});
    return connect();
}

bool usb_audio_stream(UsbAudioFormat *format)
{
    return running && configured && audio_sink != NULL && usb_audio_format(&audio, format);
}

bool usb_start(MscDisk disk)
{
    audio_sink = NULL;
    msc_init(&msc, disk);
    return connect();
}

static bool connect(void)
{
    configured = false;
    in_busy = false;
    setup_pending = false;
    power_up();
    if (!reset_core()) {
        power_down();
        return false;
    }
    reset_endpoint_zero();
    delay_ms(DISCONNECT_HOLD_MS);
    usb_write(DCTL, usb_read(DCTL) & ~DCTL_SOFT_DISCONNECT);
    running = true;
    return true;
}

void usb_poll(void)
{
    if (!running) {
        return;
    }
    uint32_t events = usb_read(GINTSTS);
    if ((events & GINT_USB_RESET) != 0) {
        handle_reset();
    }
    if ((events & GINT_ENUMERATION_DONE) != 0) {
        arm_setup();
        usb_write(GINTSTS, GINT_ENUMERATION_DONE);
    }
    if ((events & GINT_RX_LEVEL) != 0) {
        handle_receive();
    }
    if ((events & GINT_OUT_ENDPOINT) != 0) {
        handle_out_endpoints();
    }
    if ((events & GINT_IN_ENDPOINT) != 0) {
        handle_in_endpoints();
    }
    if ((events & GINT_INCOMPLETE_ISO_OUT) != 0 && audio_sink != NULL) {
        retry_missed_audio_frame();
    }
    pump_bulk_in();
}

void usb_stop(void)
{
    if (!running) {
        return;
    }
    power_down();
    running = false;
    configured = false;
}

bool usb_configured(void)
{
    return configured;
}

bool usb_ejected(void)
{
    return msc_ejected(&msc);
}

UsbTrace usb_trace(void)
{
    UsbTrace copy = trace;
    copy.msc_state = msc.state;
    return copy;
}
