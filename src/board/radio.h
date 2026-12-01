#pragma once

#include <stdbool.h>

#include "save_file.h"

void wireless_service(void);
bool wireless_connected(void);
void wireless_set_route(bool to_module);
void wireless_import(const SavedImage *image);
void wireless_export(SavedImage *image);
bool wireless_take_save_request(void);
