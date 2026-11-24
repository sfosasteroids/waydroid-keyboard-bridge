/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "maliit.h"

#include <gio/gio.h>

#define ADDRESS_NAME "org.maliit.server"
#define ADDRESS_PATH "/org/maliit/server/address"
#define ADDRESS_IFACE "org.maliit.Server.Address"
#define SERVER_PATH "/com/meego/inputmethod/uiserver1"
#define SERVER_IFACE "com.meego.inputmethod.uiserver1"
#define CONTEXT_PATH "/com/meego/inputmethod/inputcontext"

/* QEvent::KeyPress */
#define QT_KEY_PRESS 6
/* Keys from Qt::Key_Escape on have no text to commit */
#define QT_KEY_SPECIAL 0x01000000

/* The input context interface that maliit-server calls (maliit-framework's
 * minputmethodcontext1interface.xml, as seen on the wire) */
static const char context_xml[] =
    "<node>"
    " <interface name='com.meego.inputmethod.inputcontext1'>"
    "  <method name='activationLostEvent'/>"
    "  <method name='imInitiatedHide'/>"
    "  <method name='commitString'>"
    "   <arg type='s'/><arg type='i'/><arg type='i'/><arg type='i'/>"
    "  </method>"
    "  <method name='updatePreedit'>"
    "   <arg type='s'/><arg type='a(iii)'/><arg type='i'/><arg type='i'/><arg type='i'/>"
    "  </method>"
    "  <method name='keyEvent'>"
    "   <arg type='i'/><arg type='i'/><arg type='i'/><arg type='s'/>"
    "   <arg type='b'/><arg type='i'/><arg type='y'/>"
    "  </method>"
    "  <method name='updateInputMethodArea'>"
    "   <arg type='i'/><arg type='i'/><arg type='i'/><arg type='i'/>"
    "  </method>"
    "  <method name='setGlobalCorrectionEnabled'><arg type='b'/></method>"
    "  <method name='preeditRectangle'>"
    "   <arg type='b' direction='out'/><arg type='i' direction='out'/>"
    "   <arg type='i' direction='out'/><arg type='i' direction='out'/>"
    "   <arg type='i' direction='out'/>"
    "  </method>"
    "  <method name='setRedirectKeys'><arg type='b'/></method>"
    "  <method name='setDetectableAutoRepeat'><arg type='b'/></method>"
    "  <method name='setSelection'><arg type='i'/><arg type='i'/></method>"
    "  <method name='selection'>"
    "   <arg type='b' direction='out'/><arg type='s' direction='out'/>"
    "  </method>"
    "  <method name='setLanguage'><arg type='s'/></method>"
    "  <method name='notifyExtendedAttributeChanged'>"
    "   <arg type='i'/><arg type='s'/><arg type='s'/><arg type='s'/><arg type='v'/>"
    "  </method>"
    "  <method name='pluginSettingsLoaded'><arg type='a(sssia(ssibva{sv}))'/></method>"
    " </interface>"
    "</node>";

struct maliit {
    MaliitCallbacks callbacks;
    void *data;
    GDBusNodeInfo *context_info;
    GDBusConnection *peer;
    guint registration;
    gulong closed_handler;
    gboolean shown;
    /* The shown field: maliit-server replaces its whole state with every
     * update, so a change of the surrounding text sends all of it */
    MaliitField field;
    char *surrounding_text;
};

static void
server_call(Maliit *maliit, const char *method, GVariant *params)
{
    if (!maliit->peer) {
        if (params)
            g_variant_unref(g_variant_ref_sink(params));
        return;
    }
    g_dbus_connection_call(maliit->peer, NULL, SERVER_PATH, SERVER_IFACE, method, params,
                           NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
}

static void
context_method(GDBusConnection *connection, const char *sender, const char *path,
               const char *iface, const char *method, GVariant *params,
               GDBusMethodInvocation *invocation, gpointer data)
{
    Maliit *maliit = data;
    (void)connection; (void)sender; (void)path; (void)iface;

    if (!g_strcmp0(method, "commitString")) {
        const char *text;
        gint32 start, length, cursor;
        g_variant_get(params, "(&siii)", &text, &start, &length, &cursor);
        maliit->callbacks.commit(text, start, length, maliit->data);
    } else if (!g_strcmp0(method, "updatePreedit")) {
        const char *text;
        g_variant_get(params, "(&s@a(iii)iii)", &text, NULL, NULL, NULL, NULL);
        maliit->callbacks.preedit(text, maliit->data);
    } else if (!g_strcmp0(method, "keyEvent")) {
        gint32 type, key, modifiers, count;
        const char *text;
        gboolean repeat;
        guchar request;
        g_variant_get(params, "(iii&sbiy)", &type, &key, &modifiers, &text, &repeat,
                      &count, &request);
        if (type == QT_KEY_PRESS) {
            if (key >= QT_KEY_SPECIAL || !text[0])
                maliit->callbacks.key(key, maliit->data);
            else
                maliit->callbacks.commit(text, 0, 0, maliit->data);
        }
    } else if (!g_strcmp0(method, "updateInputMethodArea")) {
        gint32 x, y, width, height;
        g_variant_get(params, "(iiii)", &x, &y, &width, &height);
        maliit->callbacks.area(height, maliit->data);
    } else if (!g_strcmp0(method, "imInitiatedHide")) {
        maliit->shown = FALSE;
        maliit->callbacks.hidden(maliit->data);
    } else if (!g_strcmp0(method, "activationLostEvent")) {
        /* Another client's text field took the keyboard */
        if (maliit->shown) {
            maliit->shown = FALSE;
            maliit->callbacks.hidden(maliit->data);
        }
    } else if (!g_strcmp0(method, "preeditRectangle")) {
        g_dbus_method_invocation_return_value(invocation,
                                              g_variant_new("(biiii)", FALSE, 0, 0, 0, 0));
        return;
    } else if (!g_strcmp0(method, "selection")) {
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(bs)", FALSE, ""));
        return;
    }
    /* The others (language, corrections, extensions...) need nothing here */
    g_dbus_method_invocation_return_value(invocation, NULL);
}

static const GDBusInterfaceVTable context_vtable = { context_method, NULL, NULL, { 0 } };

static void
disconnect_peer(Maliit *maliit)
{
    if (!maliit->peer)
        return;
    if (maliit->registration)
        g_dbus_connection_unregister_object(maliit->peer, maliit->registration);
    g_signal_handler_disconnect(maliit->peer, maliit->closed_handler);
    g_object_unref(maliit->peer);
    maliit->peer = NULL;
    maliit->registration = 0;
    maliit->shown = FALSE;
}

static void
peer_closed(GDBusConnection *connection, gboolean remote, GError *error, gpointer data)
{
    Maliit *maliit = data;
    (void)connection; (void)remote; (void)error;
    g_message("maliit-server went away");
    disconnect_peer(maliit);
    maliit->callbacks.area(0, maliit->data);
}

static gboolean
connect_peer(Maliit *maliit)
{
    if (maliit->peer)
        return TRUE;

    GError *error = NULL;
    GDBusConnection *session = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (!session) {
        g_warning("No session bus: %s", error->message);
        g_error_free(error);
        return FALSE;
    }
    GVariant *reply = g_dbus_connection_call_sync(
            session, ADDRESS_NAME, ADDRESS_PATH, "org.freedesktop.DBus.Properties", "Get",
            g_variant_new("(ss)", ADDRESS_IFACE, "address"), G_VARIANT_TYPE("(v)"),
            G_DBUS_CALL_FLAGS_NONE, -1, NULL, &error);
    g_object_unref(session);
    if (!reply) {
        g_warning("Cannot find maliit-server: %s", error->message);
        g_error_free(error);
        return FALSE;
    }
    GVariant *value;
    g_variant_get(reply, "(v)", &value);
    const char *address = g_variant_get_string(value, NULL);

    maliit->peer = g_dbus_connection_new_for_address_sync(
            address, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT, NULL, NULL, &error);
    g_variant_unref(value);
    g_variant_unref(reply);
    if (!maliit->peer) {
        g_warning("Cannot connect to maliit-server: %s", error->message);
        g_error_free(error);
        return FALSE;
    }

    maliit->registration = g_dbus_connection_register_object(
            maliit->peer, CONTEXT_PATH, maliit->context_info->interfaces[0], &context_vtable,
            maliit, NULL, &error);
    if (!maliit->registration) {
        g_warning("Cannot register the input context: %s", error->message);
        g_error_free(error);
    }
    maliit->closed_handler = g_signal_connect(maliit->peer, "closed",
                                              G_CALLBACK(peer_closed), maliit);
    return TRUE;
}

static GVariant *
field_state(const MaliitField *field, gboolean focus)
{
    GVariantBuilder state;
    g_variant_builder_init(&state, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&state, "{sv}", "focusState", g_variant_new_boolean(focus));
    if (field) {
        g_variant_builder_add(&state, "{sv}", "contentType",
                              g_variant_new_int32(field->content_type));
        g_variant_builder_add(&state, "{sv}", "enterKeyType",
                              g_variant_new_int32(field->enter_key_type));
        g_variant_builder_add(&state, "{sv}", "autocapitalizationEnabled",
                              g_variant_new_boolean(field->auto_capitalize));
        g_variant_builder_add(&state, "{sv}", "predictionEnabled",
                              g_variant_new_boolean(field->prediction));
        g_variant_builder_add(&state, "{sv}", "hiddenText",
                              g_variant_new_boolean(field->hidden_text));
        g_variant_builder_add(&state, "{sv}", "surroundingText",
                              g_variant_new_string(field->surrounding_text ? field->surrounding_text : ""));
        g_variant_builder_add(&state, "{sv}", "cursorPosition",
                              g_variant_new_int32(field->cursor));
        g_variant_builder_add(&state, "{sv}", "anchorPosition",
                              g_variant_new_int32(field->cursor));
        g_variant_builder_add(&state, "{sv}", "hasSelection", g_variant_new_boolean(FALSE));
    }
    g_variant_builder_add(&state, "{sv}", "toolbarId", g_variant_new_int32(0));
    return g_variant_builder_end(&state);
}

Maliit *
maliit_new(const MaliitCallbacks *callbacks, void *data)
{
    Maliit *maliit = g_new0(Maliit, 1);
    maliit->callbacks = *callbacks;
    maliit->data = data;
    maliit->context_info = g_dbus_node_info_new_for_xml(context_xml, NULL);
    g_assert(maliit->context_info);
    return maliit;
}

void
maliit_free(Maliit *maliit)
{
    if (!maliit)
        return;
    if (maliit->shown)
        maliit_hide(maliit);
    disconnect_peer(maliit);
    g_free(maliit->surrounding_text);
    g_dbus_node_info_unref(maliit->context_info);
    g_free(maliit);
}

void
maliit_show(Maliit *maliit, const MaliitField *field)
{
    if (!connect_peer(maliit))
        return;
    g_free(maliit->surrounding_text);
    maliit->surrounding_text = g_strdup(field->surrounding_text);
    maliit->field = *field;
    maliit->field.surrounding_text = maliit->surrounding_text;
    /* maliit-server serves one input context at a time and ignores the
     * others: take it back from whichever client had it since (a Sailfish
     * app's text field), as Maliit's own input contexts do on focus in */
    server_call(maliit, "activateContext", NULL);
    server_call(maliit, "updateWidgetInformation",
                g_variant_new("(@a{sv}b)", field_state(&maliit->field, TRUE), TRUE));
    server_call(maliit, "showInputMethod", NULL);
    maliit->shown = TRUE;
}

void
maliit_hide(Maliit *maliit)
{
    if (!maliit->peer || !maliit->shown)
        return;
    server_call(maliit, "updateWidgetInformation",
                g_variant_new("(@a{sv}b)", field_state(NULL, FALSE), TRUE));
    server_call(maliit, "hideInputMethod", NULL);
    maliit->shown = FALSE;
}

void
maliit_update_surrounding(Maliit *maliit, const char *text, int cursor)
{
    if (!maliit->peer || !maliit->shown)
        return;
    g_free(maliit->surrounding_text);
    maliit->surrounding_text = g_strdup(text);
    maliit->field.surrounding_text = maliit->surrounding_text;
    maliit->field.cursor = cursor;
    server_call(maliit, "updateWidgetInformation",
                g_variant_new("(@a{sv}b)", field_state(&maliit->field, TRUE), FALSE));
}
