#ifndef BLUETOOTH_H
#define BLUETOOTH_H

#include <stddef.h>

int bluetooth_connect_audio_device(char *address, size_t address_size);

int bluetooth_disconnect_audio_device(const char *address);

#endif