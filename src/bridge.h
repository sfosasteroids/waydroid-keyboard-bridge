/*
 * The binder service "sailfishkeyboard" in Android's service manager
 * (Waydroid's binder device), for Android's input method
 * (org.sailfishos.waydroid.keyboard: IKeyboardBridge.aidl and
 * IKeyboardClient.aidl there). It serves the system uid only, which the
 * input method runs as: no other Android app can receive what is typed.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKB_BRIDGE_H
#define WKB_BRIDGE_H

#include "maliit.h"

typedef struct bridge Bridge;

/* Requests from the input method; called on the main loop */
typedef struct bridge_callbacks {
    void (*show)(const MaliitField *field, void *data);
    void (*hide)(void *data);
    void (*update_surrounding)(const char *text, int cursor, void *data);
    /* The input method went away (Android stopped, input method changed) */
    void (*client_gone)(void *data);
    /* Android's audio mode (AudioManager.MODE_*) */
    void (*audio_mode)(int mode, void *data);
} BridgeCallbacks;

/* Registers the service whenever Android's service manager is there */
Bridge *bridge_new(const char *device, const BridgeCallbacks *callbacks, void *data);
void bridge_free(Bridge *bridge);

/* Calls on the input method, when there is one */
void bridge_commit_text(Bridge *bridge, const char *text, int replace_start, int replace_length);
void bridge_set_composing_text(Bridge *bridge, const char *text);
void bridge_send_key(Bridge *bridge, int qt_key);
void bridge_set_keyboard_height(Bridge *bridge, int height);
void bridge_hidden(Bridge *bridge);
/* Whether the host's display is on: Android sleeps while it is off (also
 * sent to an input method that connects later) */
void bridge_set_interactive(Bridge *bridge, int interactive);

#endif
