#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    WIRELESS_NAME_BYTES = 24,
    WIRELESS_MAX_LIST = 14
};

typedef enum WirelessState {
    WIRELESS_OFF,
    WIRELESS_STARTING,
    WIRELESS_READY,
    WIRELESS_SCANNING,
    WIRELESS_CONNECTING,
    WIRELESS_CONNECTED,
    WIRELESS_NO_REPLY
} WirelessState;

typedef struct WirelessEntry {
    char name[WIRELESS_NAME_BYTES];
    bool saved;
    bool connected;
} WirelessEntry;

void wireless_set_power(bool on);
WirelessState wireless_state(void);
bool wireless_failed(void);
void wireless_scan(void);
int wireless_list_count(void);
WirelessEntry wireless_list_entry(int index);
void wireless_choose(int index);
bool wireless_connected_name(char *name, int capacity);
