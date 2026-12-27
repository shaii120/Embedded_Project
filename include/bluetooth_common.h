#ifndef BLUETOOTH_COMMON_H
#define BLUETOOTH_COMMON_H

#include <gio/gio.h>

GDBusConnection *connect_to_system_bus(void);
GDBusObjectManager *create_object_manager(GDBusConnection *connection);
gboolean device_supports_audio_sink(GDBusProxy *device);

#endif