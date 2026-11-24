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
#include "display.h"
#include "maliit.h"

#include <glib-unix.h>

#define DEFAULT_DEVICE "/dev/puddlejumper"

typedef struct app {
    Bridge *bridge;
    Maliit *maliit;
    DisplayWatch *display;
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
    bridge_set_interactive(app->bridge, on);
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
    static const BridgeCallbacks bridge_callbacks = {
        on_show, on_hide, on_update_surrounding, on_client_gone,
    };
    static const MaliitCallbacks maliit_callbacks = {
        on_commit, on_preedit, on_key, on_area, on_hidden,
    };

    App app = { NULL, NULL, NULL };
    app.maliit = maliit_new(&maliit_callbacks, &app);
    app.bridge = bridge_new(argc > 1 ? argv[1] : DEFAULT_DEVICE, &bridge_callbacks, &app);
    if (!app.bridge) {
        maliit_free(app.maliit);
        return 1;
    }

    app.display = display_watch_new(on_display, &app);

    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    g_unix_signal_add(SIGTERM, quit, loop);
    g_unix_signal_add(SIGINT, quit, loop);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);

    display_watch_free(app.display);
    bridge_free(app.bridge);
    maliit_free(app.maliit);
    return 0;
}
