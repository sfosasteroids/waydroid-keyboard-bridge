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
#include <glib-unix.h>

#define DEFAULT_DEVICE "/dev/puddlejumper"

typedef struct app {
    Bridge *bridge;
    Maliit *maliit;
    DisplayWatch *display;
    Call *call;
    const char *device;
    GFileMonitor *device_monitor;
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
 * container's nodes are made later), so the bridge starts once it is there. */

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
    app->bridge = bridge_new(app->device, &bridge_callbacks, app);
    if (!app->bridge)
        return FALSE;
    g_message("Binder device %s: serving the keyboard", app->device);
    if (app->display_on >= 0)
        bridge_set_interactive(app->bridge, app->display_on);
    return TRUE;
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
        g_clear_object(&app->device_monitor);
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

    App app = { NULL, NULL, NULL, NULL, argc > 1 ? argv[1] : DEFAULT_DEVICE, NULL, -1 };
    app.call = call_new();
    app.maliit = maliit_new(&maliit_callbacks, &app);
    app.display = display_watch_new(on_display, &app);

    if (!start_bridge(&app)) {
        GFile *file = g_file_new_for_path(app.device);
        GError *error = NULL;
        app.device_monitor = g_file_monitor_file(file, G_FILE_MONITOR_NONE, NULL, &error);
        g_object_unref(file);
        if (!app.device_monitor) {
            g_warning("Cannot watch %s: %s", app.device, error->message);
            g_error_free(error);
            display_watch_free(app.display);
            maliit_free(app.maliit);
            return 1;
        }
        g_signal_connect(app.device_monitor, "changed", G_CALLBACK(on_device_changed), &app);
        g_message("Waiting for the binder device %s", app.device);
        /* It may have come between the test and the watch */
        if (start_bridge(&app))
            g_clear_object(&app.device_monitor);
    }

    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    g_unix_signal_add(SIGTERM, quit, loop);
    g_unix_signal_add(SIGINT, quit, loop);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);

    g_clear_object(&app.device_monitor);
    call_free(app.call);
    display_watch_free(app.display);
    bridge_free(app.bridge);
    maliit_free(app.maliit);
    return 0;
}
