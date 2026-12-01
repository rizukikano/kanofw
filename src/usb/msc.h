#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    MSC_SECTOR_BYTES = 512
};

typedef struct MscDisk {
    bool (*read)(void *context, uint32_t lba, uint32_t count, void *buffer);
    bool (*write)(void *context, uint32_t lba, const void *buffer);
    uint32_t sectors;
    void *context;
} MscDisk;

typedef struct Msc {
    MscDisk disk;
    uint8_t sector[MSC_SECTOR_BYTES];
    uint32_t tag;
    uint32_t host_left;
    uint32_t residue;
    uint32_t data_left;
    uint32_t lba;
    uint16_t position;
    uint16_t filled;
    uint8_t state;
    uint8_t status;
    uint8_t sense_key;
    uint8_t sense_code;
    bool host_in;
    bool stall_pending;
    bool ejected;
} Msc;

void msc_init(Msc *msc, MscDisk disk);
void msc_reset(Msc *msc);
void msc_receive(Msc *msc, const uint8_t *packet, uint32_t length);
bool msc_next_in(Msc *msc, uint8_t *out, uint32_t capacity, uint32_t *length);
bool msc_take_stall_in(Msc *msc);
void msc_halt_cleared(Msc *msc, uint8_t endpoint);
bool msc_ejected(const Msc *msc);
