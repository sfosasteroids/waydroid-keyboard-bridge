/*
 * waydroid-keyboard-bridge: the Sailfish keyboard for Waydroid's Android
 * apps. Android's input method (org.sailfishos.waydroid.keyboard) asks
 * through binder for the keyboard when a text field has focus; this shows
 * the Sailfish keyboard (maliit) over the app's window and passes on what is
 * typed. It also tells Android whether the host's display is on, so that
 * Android sleeps with it.
 *
 *   waydroid-keyboard-bridge [binder device]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "bridge.h"
#include "call.h"
#include "display.h"
#include "maliit.h"

#include <gio/gio.h>
#include <stdlib.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <unistd.h>

#define DEFAULT_DEVICE "/dev/puddlejumper"

typedef struct app {
    Bridge *bridge;
    Maliit *maliit;
    DisplayWatch *display;
    Call *call;
    const char *device;
    GFileMonitor *device_monitor; /* the device's name (a link in /dev) */
    GFileMonitor *node_monitor;   /* the node it points to (in a binderfs) */
    char *node;
    int display_on; /* -1: not known yet */
} App;

/* The input method's requests */

static void
on_show(const MaliitField *field, void *data)
{
    App *app = data;
    maliit_show(app->maliit, field);
}

static void
on_hide(void *data)
{
    App *app = data;
    maliit_hide(app->maliit);
}

static void
on_update_surrounding(const char *text, int cursor, void *data)
{
    App *app = data;
    maliit_update_surrounding(app->maliit, text, cursor);
}

static void
on_audio_mode(int mode, void *data)
{
    App *app = data;
    call_set_audio_mode(app->call, mode);
}

static void
on_client_gone(void *data)
{
    App *app = data;
    maliit_hide(app->maliit);
}

/* The keyboard's input */

static void
on_commit(const char *text, int replace_start, int replace_length, void *data)
{
    App *app = data;
    bridge_commit_text(app->bridge, text, replace_start, replace_length);
}

static void
on_preedit(const char *text, void *data)
{
    App *app = data;
    bridge_set_composing_text(app->bridge, text);
}

static void
on_key(int qt_key, void *data)
{
    App *app = data;
    bridge_send_key(app->bridge, qt_key);
}

static void
on_area(int height, void *data)
{
    App *app = data;
    bridge_set_keyboard_height(app->bridge, height);
}

static void
on_hidden(void *data)
{
    App *app = data;
    bridge_hidden(app->bridge);
}

/* The host's display */

static void
on_display(int on, void *data)
{
    App *app = data;
    app->display_on = on ? 1 : 0;
    bridge_set_interactive(app->bridge, on);
}

/* Waydroid's binder device: it may come after this service (at boot, the
 * container's nodes are made later), and it may be there but not open to the
 * user yet: the kernel makes binderfs nodes root's only, and Waydroid makes
 * them everyone's when its container service starts, which may be long after
 * the session (on demand). So the bridge starts once the device is there and
 * can be opened: the device's name is watched for its creation, and the node
 * it leads to for its mode change (a chmod of the node is not an event on a
 * link that points to it). */

static gboolean
start_bridge(App *app)
{
    static const BridgeCallbacks bridge_callbacks = {
        on_show, on_hide, on_update_surrounding, on_client_gone, on_audio_mode,
    };

    if (app->bridge)
        return TRUE;
    if (!g_file_test(app->device, G_FILE_TEST_EXISTS))
        return FALSE;
    if (g_access(app->device, R_OK | W_OK) != 0)
        return FALSE; /* not the user's yet: Waydroid's container service opens it */
    app->bridge = bridge_new(app->device, &bridge_callbacks, app);
    if (!app->bridge)
        return FALSE;
    g_message("Binder device %s: serving the keyboard", app->device);
    if (app->display_on >= 0)
        bridge_set_interactive(app->bridge, app->display_on);
    return TRUE;
}

static void watch_node(App *app);

static void
stop_watching(App *app)
{
    g_clear_object(&app->device_monitor);
    g_clear_object(&app->node_monitor);
    g_clear_pointer(&app->node, g_free);
}

static void
on_device_changed(GFileMonitor *monitor, GFile *file, GFile *other,
                  GFileMonitorEvent event, gpointer data)
{
    App *app = data;
    (void)monitor; (void)file; (void)other;
    if (event != G_FILE_MONITOR_EVENT_CREATED && event != G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED)
        return;
    if (start_bridge(app))
        stop_watching(app);
    else
        watch_node(app); /* the name may lead somewhere else now */
}

static GFileMonitor *
monitor_file(const char *path, App *app)
{
    GFile *file = g_file_new_for_path(path);
    GError *error = NULL;
    GFileMonitor *monitor = g_file_monitor_file(file, G_FILE_MONITOR_NONE, NULL, &error);
    g_object_unref(file);
    if (!monitor) {
        g_warning("Cannot watch %s: %s", path, error->message);
        g_error_free(error);
        return NULL;
    }
    g_signal_connect(monitor, "changed", G_CALLBACK(on_device_changed), app);
    return monitor;
}

/* The node the device's name leads to, when that is another file */
static void
watch_node(App *app)
{
    char *node = realpath(app->device, NULL);
    if (!node || g_strcmp0(node, app->device) == 0 || g_strcmp0(node, app->node) == 0) {
        free(node);
        return;
    }
    g_clear_object(&app->node_monitor);
    g_free(app->node);
    app->node = g_strdup(node);
    free(node);
    app->node_monitor = monitor_file(app->node, app);
}

static gboolean
quit(gpointer loop)
{
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

int
main(int argc, char **argv)
{
    static const MaliitCallbacks maliit_callbacks = {
        on_commit, on_preedit, on_key, on_area, on_hidden,
    };

    App app = { NULL, NULL, NULL, NULL, argc > 1 ? argv[1] : DEFAULT_DEVICE, NULL, NULL, NULL, -1 };
    app.call = call_new();
    app.maliit = maliit_new(&maliit_callbacks, &app);
    app.display = display_watch_new(on_display, &app);

    if (!start_bridge(&app)) {
        app.device_monitor = monitor_file(app.device, &app);
        if (!app.device_monitor) {
            call_free(app.call);
            display_watch_free(app.display);
            maliit_free(app.maliit);
            return 1;
        }
        watch_node(&app);
        g_message("Waiting for the binder device %s%s%s", app.device,
                  app.node ? " -> " : "", app.node ? app.node : "");
        /* It may have come, or opened, between the test and the watches */
        if (start_bridge(&app))
            stop_watching(&app);
    }

    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    g_unix_signal_add(SIGTERM, quit, loop);
    g_unix_signal_add(SIGINT, quit, loop);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);

    stop_watching(&app);
    call_free(app.call);
    display_watch_free(app.display);
    bridge_free(app.bridge);
    maliit_free(app.maliit);
    return 0;
}
