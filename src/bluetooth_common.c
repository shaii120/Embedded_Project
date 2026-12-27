#include <stdio.h>
#include "bluetooth_common.h"

#define AUDIO_SINK_UUID "0000110b-0000-1000-8000-00805f9b34fb"

GDBusConnection *connect_to_system_bus(void)
{
    GError *error = NULL;
    GDBusConnection *connection;

    connection = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);

    if (connection == NULL)
    {
        fprintf(stderr, "Failed to connect to system bus: %s\n",
                error != NULL ? error->message : "Unknown error");
        g_clear_error(&error);
    }

    return connection;
}

GDBusObjectManager *create_object_manager(GDBusConnection *connection)
{
    GError *error = NULL;
    GDBusObjectManager *manager;

    manager = g_dbus_object_manager_client_new_sync(
        connection,
        G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE,
        "org.bluez",
        "/",
        NULL,
        NULL,
        NULL,
        NULL,
        &error
    );

    if (manager == NULL)
    {
        fprintf(
            stderr,
            "Failed to create BlueZ object manager: %s\n",
            error != NULL ? error->message : "Unknown error"
        );

        g_clear_error(&error);
    }

    return manager;
}

gboolean device_supports_audio_sink(GDBusProxy *device)
{
    GVariant *uuids;
    GVariantIter iter;
    const gchar *uuid;
    gboolean found = FALSE;

    uuids = g_dbus_proxy_get_cached_property(device, "UUIDs");

    if (uuids != NULL)
    {
        g_variant_iter_init(&iter, uuids);

        while (g_variant_iter_loop(&iter, "&s", &uuid) && !found)
        {
            found = g_str_equal(uuid, AUDIO_SINK_UUID);
        }

        g_variant_unref(uuids);
    }

    return found;
}