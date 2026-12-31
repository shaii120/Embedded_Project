#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bluetooth.h"
#include "config.h"
#include "bluetooth_common.h"

#define RSSI_CAPACITY_INCREMENT 8
#define DISCOVERY_MIN_RSSI (-100)
#define BLUETOOTH_SCAN_TIME_S 10

typedef struct
{
    GDBusConnection *connection;
    GMainLoop *loop;
    GHashTable *devices;
    GDBusObjectManager *object_manager;
    gulong object_added_handler;
    gboolean discovery_started;
} ScanContext;

typedef struct
{
    gchar *name;
    gint16 *rssi_samples;
    guint sample_count;
    guint sample_capacity;
} BluetoothDevice;

static BluetoothDevice *get_or_create_device(
    GHashTable *devices,
    const gchar *address,
    const gchar *name)
{
    BluetoothDevice *device = g_hash_table_lookup(devices, address);

    if (device == NULL)
    {
        device = g_new0(BluetoothDevice, 1);
        device->name = g_strdup(name);
        g_hash_table_insert(devices, g_strdup(address), device);
    }
    else if (name != NULL && device->name == NULL)
    {
        device->name = g_strdup(name);
    }

    return device;
}

static gint compare_rssi(const void *a, const void *b)
{
    gint16 first = *(const gint16 *)a;
    gint16 second = *(const gint16 *)b;

    return (first > second) - (first < second);
}

static gboolean calculate_median_rssi(BluetoothDevice *device, double *median)
{
    guint middle = device->sample_count / 2;

    if (device->sample_count == 0)
    {
        return FALSE;
    }

    qsort(device->rssi_samples, device->sample_count, sizeof(gint16), compare_rssi);

    if (device->sample_count % 2 == 1)
    {
        *median = device->rssi_samples[middle];
    }
    else
    {
        *median = (device->rssi_samples[middle - 1] +
                   device->rssi_samples[middle]) / 2.0;
    }

    return TRUE;
}

static gchar *select_best_device(GHashTable *devices)
{
    GHashTableIter iterator;
    gpointer key;
    gpointer value;
    gchar *best_address = NULL;
    double best_median = 0;

    g_hash_table_iter_init(&iterator, devices);

    while (g_hash_table_iter_next(&iterator, &key, &value))
    {
        BluetoothDevice *device = value;
        double median;

        if (calculate_median_rssi(device, &median) &&
            (best_address == NULL || median > best_median))
        {
            best_median = median;
            best_address = key;
        }
    }

    return best_address;
}

static int start_discovery(GDBusConnection *connection)
{
    GError *error = NULL;
    GVariant *result;

    result = g_dbus_connection_call_sync(
        connection,
        "org.bluez",
        "/org/bluez/hci0",
        "org.bluez.Adapter1",
        "StartDiscovery",
        NULL,
        NULL,
        G_DBUS_CALL_FLAGS_NONE,
        -1,
        NULL,
        &error
    );

    if (result == NULL)
    {
        fprintf(stderr, "Discovery failed: %s\n",
                error != NULL ? error->message : "Unknown error");
        g_clear_error(&error);
        return -1;
    }

    g_variant_unref(result);

    return 0;
}

static void add_rssi_sample(BluetoothDevice *device, gint16 rssi)
{
    if (device->sample_count == device->sample_capacity)
    {
        device->sample_capacity += RSSI_CAPACITY_INCREMENT;
        device->rssi_samples = g_realloc(
            device->rssi_samples,
            device->sample_capacity * sizeof(gint16)
        );
    }

    device->rssi_samples[device->sample_count] = rssi;
    device->sample_count++;
}

static void update_device_rssi(
    ScanContext *context,
    GDBusProxy *proxy,
    gint16 rssi)
{
    const gchar *object_path = g_dbus_proxy_get_object_path(proxy);
    const gchar *address_start = g_strrstr(object_path, "/dev_");
    GVariant *name_value;
    const gchar *name;
    gchar *address;
    BluetoothDevice *device;

    if (address_start == NULL)
    {
        return;
    }

    address = g_strdup(address_start + strlen("/dev_"));
    g_strdelimit(address, "_", ':');

    name_value = g_dbus_proxy_get_cached_property(proxy, "Name");
    name = (name_value != NULL) ? g_variant_get_string(name_value, NULL) : NULL;

    device = get_or_create_device(context->devices, address, name);
    add_rssi_sample(device, rssi);

    g_clear_pointer(&name_value, g_variant_unref);
    g_free(address);
}

static void on_interface_proxy_properties_changed(
    GDBusProxy *proxy,
    GVariant *changed_properties,
    const gchar * const *,
    gpointer user_data)
{
    GVariant *rssi_value;
    ScanContext *context = user_data;

    rssi_value = g_variant_lookup_value(
        changed_properties,
        "RSSI",
        G_VARIANT_TYPE_INT16
    );

    if (rssi_value != NULL)
    {
        update_device_rssi(context, proxy, g_variant_get_int16(rssi_value));
        g_variant_unref(rssi_value);
    }
}

static void subscribe_device_properties(ScanContext *context, GDBusObject *object)
{
    GDBusInterface *interface;
    GDBusProxy *device;

    interface = g_dbus_object_get_interface(object, "org.bluez.Device1");

    if (interface == NULL)
    {
        return;
    }

    device = G_DBUS_PROXY(interface);

    if (device_supports_audio_sink(device))
    {
        g_signal_connect(
            device,
            "g-properties-changed",
            G_CALLBACK(on_interface_proxy_properties_changed),
            context
        );
    }

    g_object_unref(interface);
}

static void subscribe_existing_devices(ScanContext *context)
{
    GList *objects = g_dbus_object_manager_get_objects(context->object_manager);

    for (GList *object = objects; object != NULL; object = object->next)
    {
        subscribe_device_properties(context, object->data);
    }

    g_list_free_full(objects, g_object_unref);
}

static gboolean stop_discovery(gpointer user_data)
{
    ScanContext *context = user_data;
    GError *error = NULL;
    GVariant *result;

    result = g_dbus_connection_call_sync(
        context->connection,
        "org.bluez",
        "/org/bluez/hci0",
        "org.bluez.Adapter1",
        "StopDiscovery",
        NULL,
        NULL,
        G_DBUS_CALL_FLAGS_NONE,
        -1,
        NULL,
        &error
    );

    if (result != NULL)
    {
        g_variant_unref(result);
    }

    if (error != NULL)
    {
        fprintf(stderr, "StopDiscovery failed: %s\n", error->message);
        g_error_free(error);
    }

    context->discovery_started = FALSE;
    g_main_loop_quit(context->loop);

    return G_SOURCE_REMOVE;
}

static int run_event_loop(ScanContext *context)
{
    if (g_timeout_add_seconds(BLUETOOTH_SCAN_TIME_S, stop_discovery, context) == 0)
    {
        return -1;
    }

    g_main_loop_run(context->loop);

    return 0;
}

static int connect_device(GDBusConnection *connection, const gchar *address)
{
    GError *error = NULL;
    GVariant *result;
    gchar *device_path = g_strdup_printf(BLUEZ_DEVICE_PATH_FORMAT, address);

    g_strdelimit(device_path, ":", '_');

    result = g_dbus_connection_call_sync(
        connection,
        "org.bluez",
        device_path,
        "org.bluez.Device1",
        "Connect",
        NULL,
        NULL,
        G_DBUS_CALL_FLAGS_NONE,
        -1,
        NULL,
        &error
    );

    if (result == NULL)
    {
        fprintf(stderr, "Device connection failed: %s\n",
                error != NULL ? error->message : "Unknown error");
        g_clear_error(&error);
        g_free(device_path);
        return -1;
    }

    g_variant_unref(result);
    g_free(device_path);

    return 0;
}

static void free_bluetooth_device(gpointer data)
{
    BluetoothDevice *device = data;

    g_free(device->name);
    g_free(device->rssi_samples);
    g_free(device);
}

static GHashTable *create_device_table(void)
{
    return g_hash_table_new_full(
        g_str_hash,
        g_str_equal,
        g_free,
        free_bluetooth_device
    );
}

static void add_discovered_device(ScanContext *context, GDBusObject *object)
{
    GDBusInterface *interface;
    GDBusProxy *device;
    GVariant    *address_value,
                *name_value,
                *rssi_value;
    const gchar *address,
                *name;

    interface = g_dbus_object_get_interface(object, "org.bluez.Device1");

    if (interface == NULL)
    {
        return;
    }

    device = G_DBUS_PROXY(interface);

    if (!device_supports_audio_sink(device))
    {
        g_object_unref(interface);
        return;
    }

    address_value = g_dbus_proxy_get_cached_property(device, "Address");
    name_value = g_dbus_proxy_get_cached_property(device, "Name");
    rssi_value = g_dbus_proxy_get_cached_property(device, "RSSI");

    if (address_value != NULL)
    {
        address = g_variant_get_string(address_value, NULL);
        name = (name_value != NULL) ? g_variant_get_string(name_value, NULL) : NULL;
        get_or_create_device(context->devices, address, name);

        if (rssi_value != NULL)
        {
            add_rssi_sample(
                get_or_create_device(context->devices, address, name),
                g_variant_get_int16(rssi_value)
            );
        }
    }
    
    g_clear_pointer(&address_value, g_variant_unref);
    g_clear_pointer(&name_value, g_variant_unref);
    g_clear_pointer(&rssi_value, g_variant_unref);
    g_object_unref(interface);
}

static void on_object_added(
    GDBusObjectManager *,
    GDBusObject *object,
    gpointer user_data)
{
    ScanContext *context = user_data;

    add_discovered_device(context, object);
    subscribe_device_properties(context, object);
}

static gulong subscribe_object_added(ScanContext *context)
{
    return g_signal_connect(
        context->object_manager,
        "object-added",
        G_CALLBACK(on_object_added),
        context
    );
}

static void print_device_samples(const gchar *address, BluetoothDevice *device)
{
    double median = -1;

    printf("Device: %s\n", device->name != NULL ? device->name : "Unknown");
    printf("Address: %s\n", address);
    printf("RSSI samples (%u): ", device->sample_count);

    for (guint i = 0; i < device->sample_count; i++)
    {
        printf("%d", device->rssi_samples[i]);

        if (i + 1 < device->sample_count)
        {
            printf(", ");
        }
    }

    if (calculate_median_rssi(device, &median))
    {
        printf("\nRSSI Median: %.1f\n", median);
    }
    else
    {
        printf("\nRSSI Median: N/A\n");
    }

    printf("\n\n");
}

static void print_all_device_samples(GHashTable *devices)
{
    GHashTableIter iter;
    gpointer key;
    gpointer value;

    g_hash_table_iter_init(&iter, devices);

    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        print_device_samples(key, value);
    }
}

static gboolean set_discovery_filter(GDBusConnection *connection)
{
    GError *error = NULL;
    GVariantBuilder builder;
    GVariant *result;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(
        &builder,
        "{sv}",
        "RSSI",
        g_variant_new_int16(DISCOVERY_MIN_RSSI)
    );

    result = g_dbus_connection_call_sync(
        connection,
        "org.bluez",
        "/org/bluez/hci0",
        "org.bluez.Adapter1",
        "SetDiscoveryFilter",
        g_variant_new("(@a{sv})", g_variant_builder_end(&builder)),
        NULL,
        G_DBUS_CALL_FLAGS_NONE,
        -1,
        NULL,
        &error
    );

    if (result == NULL)
    {
        fprintf(stderr, "SetDiscoveryFilter failed: %s\n",
                error != NULL ? error->message : "Unknown error");
        g_clear_error(&error);
        return FALSE;
    }

    g_variant_unref(result);

    return TRUE;
}

static void cleanup_scan(ScanContext *context)
{
    if (context->discovery_started)
    {
        stop_discovery(context);
    }

    if (context->object_added_handler != 0)
    {
        g_signal_handler_disconnect(
            context->object_manager,
            context->object_added_handler
        );

        context->object_added_handler = 0;
    }

    if (context->object_manager != NULL)
    {
        g_object_unref(context->object_manager);
        context->object_manager = NULL;
    }

    if (context->devices != NULL)
    {
        g_hash_table_unref(context->devices);
        context->devices = NULL;
    }

    if (context->loop != NULL)
    {
        g_main_loop_unref(context->loop);
        context->loop = NULL;
    }

    if (context->connection != NULL)
    {
        g_object_unref(context->connection);
        context->connection = NULL;
    }
}

int bluetooth_disconnect_audio_device(const char *address)
{
    GDBusConnection *connection;
    GError *error = NULL;
    GVariant *result;
    gchar *device_path;
    gchar *remote_error;

    if (address == NULL || address[0] == '\0')
    {
        return 0;
    }

    connection = connect_to_system_bus();
    if (connection == NULL)
    {
        return -1;
    }

    device_path = g_strdup_printf(BLUEZ_DEVICE_PATH_FORMAT, address);
    g_strdelimit(device_path, ":", '_');

    result = g_dbus_connection_call_sync(
        connection,
        "org.bluez",
        device_path,
        "org.bluez.Device1",
        "Disconnect",
        NULL,
        NULL,
        G_DBUS_CALL_FLAGS_NONE,
        -1,
        NULL,
        &error
    );

    g_free(device_path);
    g_object_unref(connection);

    if (result == NULL)
    {
        remote_error = g_dbus_error_get_remote_error(error);

        if (g_strcmp0(remote_error, "org.bluez.Error.NotConnected") == 0)
        {
            g_free(remote_error);
            g_clear_error(&error);
            return 0;
        }

        fprintf(stderr, "Device disconnection failed: %s\n",
                error != NULL ? error->message : "Unknown error");

        g_free(remote_error);
        g_clear_error(&error);
        return -1;
    }

    g_variant_unref(result);
    return 0;
}

int bluetooth_connect_audio_device(char *address, size_t address_size)
{
    ScanContext context = {0};
    gchar *best_device;
    int status = 1;

    if (address == NULL || address_size < BLUETOOTH_ADDRESS_SIZE)
    {
        return 1;
    }
    
    context.connection = connect_to_system_bus();
    if (context.connection == NULL)
    {
        cleanup_scan(&context);
        return 1;
    }

    context.object_manager = create_object_manager(context.connection);
    if (context.object_manager == NULL)
    {
        cleanup_scan(&context);
        return 1;
    }

    context.loop = g_main_loop_new(NULL, FALSE);
    context.devices = create_device_table();
    if (context.loop == NULL || context.devices == NULL)
    {
        fprintf(stderr, "Failed to initialize scan resources\n");
        cleanup_scan(&context);
        return 1;
    }

    printf("Connected to system bus\n");

    context.object_added_handler = subscribe_object_added(&context);
    if (context.object_added_handler == 0)
    {
        fprintf(stderr, "Failed to subscribe to object-added signal\n");
        cleanup_scan(&context);
        return 1;
    }

    subscribe_existing_devices(&context);

    if (!set_discovery_filter(context.connection))
    {
        cleanup_scan(&context);
        return 1;
    }

    if (start_discovery(context.connection) != 0)
    {
        cleanup_scan(&context);
        return 1;
    }

    context.discovery_started = TRUE;

    if (run_event_loop(&context) != 0)
    {
        cleanup_scan(&context);
        return 1;
    }

    print_all_device_samples(context.devices);

    best_device = select_best_device(context.devices);
    if (best_device != NULL)
    {
        printf("Selected device: %s\n", best_device);
        status = connect_device(context.connection, best_device);

        if (status == 0)
        {
            snprintf(address, address_size, "%s", best_device);
        }
    }
    else
    {
        fprintf(stderr, "No suitable audio device found\n");
    }

    cleanup_scan(&context);

    return status;
}