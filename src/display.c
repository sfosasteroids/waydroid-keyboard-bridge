/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "display.h"

#include <gio/gio.h>

#define MCE_SERVICE "com.nokia.mce"
#define MCE_REQUEST_PATH "/com/nokia/mce/request"
#define MCE_REQUEST_IFACE "com.nokia.mce.request"
#define MCE_SIGNAL_PATH "/com/nokia/mce/signal"
#define MCE_SIGNAL_IFACE "com.nokia.mce.signal"

struct display_watch {
    DisplayChanged changed;
    void *data;
    GDBusConnection *bus;
    guint subscription;
    GCancellable *cancellable;
    int on; /* -1: not known yet */
};

/* mce's states: "on", "dimmed", "off" */
static void
set_state(DisplayWatch *watch, const char *state)
{
    int on = g_strcmp0(state, "off") != 0;
    if (on == watch->on)
        return;
    watch->on = on;
    watch->changed(on, watch->data);
}

static void
status_changed(GDBusConnection *bus, const char *sender, const char *path,
               const char *iface, const char *signal, GVariant *params, gpointer data)
{
    (void)bus; (void)sender; (void)path; (void)iface; (void)signal;
    const char *state;
    if (g_variant_is_of_type(params, G_VARIANT_TYPE("(s)"))) {
        g_variant_get(params, "(&s)", &state);
        set_state(data, state);
    }
}

static void
got_status(GObject *bus, GAsyncResult *result, gpointer data)
{
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), result, &error);
    if (!reply) {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            g_warning("Cannot get the display state from mce: %s", error->message);
        g_error_free(error);
        return;
    }
    const char *state;
    g_variant_get(reply, "(&s)", &state);
    DisplayWatch *watch = data;
    /* A change signalled meanwhile is newer */
    if (watch->on < 0)
        set_state(watch, state);
    g_variant_unref(reply);
}

DisplayWatch *
display_watch_new(DisplayChanged changed, void *data)
{
    GError *error = NULL;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
    if (!bus) {
        g_warning("No system bus: %s", error->message);
        g_error_free(error);
        return NULL;
    }

    DisplayWatch *watch = g_new0(DisplayWatch, 1);
    watch->changed = changed;
    watch->data = data;
    watch->bus = bus;
    watch->on = -1;
    watch->cancellable = g_cancellable_new();
    watch->subscription = g_dbus_connection_signal_subscribe(
            bus, MCE_SERVICE, MCE_SIGNAL_IFACE, "display_status_ind", MCE_SIGNAL_PATH,
            NULL, G_DBUS_SIGNAL_FLAGS_NONE, status_changed, watch, NULL);
    g_dbus_connection_call(bus, MCE_SERVICE, MCE_REQUEST_PATH, MCE_REQUEST_IFACE,
                           "get_display_status", NULL, G_VARIANT_TYPE("(s)"),
                           G_DBUS_CALL_FLAGS_NONE, -1, watch->cancellable, got_status, watch);
    return watch;
}

void
display_watch_free(DisplayWatch *watch)
{
    if (!watch)
        return;
    g_cancellable_cancel(watch->cancellable);
    g_object_unref(watch->cancellable);
    g_dbus_connection_signal_unsubscribe(watch->bus, watch->subscription);
    g_object_unref(watch->bus);
    g_free(watch);
}
