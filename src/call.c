/*
 * Calls in Android apps as calls on Sailfish OS (call.h).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "call.h"

#include <gio/gio.h>
#include <resource.h> /* libresource, in includedir/resource */

/* android.media.AudioManager */
enum {
    MODE_NORMAL = 0,
    MODE_RINGTONE = 1,
    MODE_IN_CALL = 2,
    MODE_IN_COMMUNICATION = 3,
    MODE_CALL_SCREENING = 4,
};

struct call {
    int mode;
    resource_set_t *resources;
    gboolean granted;
};

static void
granted(resource_set_t *set, uint32_t resources, void *data)
{
    Call *call = data;
    (void)set;
    call->granted = resources != 0;
    g_message("Call audio %s by the policy", resources ? "granted" : "not granted");
}

static void
set_mce_call_state(const char *state)
{
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (!bus)
        return;
    g_dbus_connection_call(bus, "com.nokia.mce", "/com/nokia/mce/request",
                           "com.nokia.mce.request", "req_call_state_change",
                           g_variant_new("(ss)", state, "normal"), NULL,
                           G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
    g_object_unref(bus);
}

Call *
call_new(void)
{
    Call *call = g_new0(Call, 1);
    call->mode = MODE_NORMAL;
    return call;
}

static void
release(Call *call)
{
    if (!call->resources)
        return;
    resource_set_release(call->resources);
    resource_set_destroy(call->resources);
    call->resources = NULL;
    call->granted = FALSE;
}

void
call_free(Call *call)
{
    if (!call)
        return;
    if (call->mode != MODE_NORMAL)
        set_mce_call_state("none");
    release(call);
    g_free(call);
}

void
call_set_audio_mode(Call *call, int mode)
{
    if (!call || mode == call->mode)
        return;
    g_message("Android's audio mode %d", mode);
    call->mode = mode;

    gboolean active = mode == MODE_IN_CALL || mode == MODE_IN_COMMUNICATION
                      || mode == MODE_CALL_SCREENING;
    if (active) {
        if (!call->resources) {
            call->resources = resource_set_create("aliencall",
                                                  RESOURCE_AUDIO_PLAYBACK | RESOURCE_AUDIO_RECORDING,
                                                  0, 0, granted, call);
            if (call->resources) {
                resource_set_configure_audio(call->resources, "aliencall", 0, NULL);
                resource_set_acquire(call->resources);
            } else {
                g_warning("No resource set for the call");
            }
        }
        set_mce_call_state("active");
    } else {
        release(call);
        set_mce_call_state(mode == MODE_RINGTONE ? "ringing" : "none");
    }
}
