/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "bridge.h"

#include <gbinder.h>

#define SERVICE_NAME "sailfishkeyboard"
#define BRIDGE_IFACE "org.sailfishos.waydroid.keyboard.IKeyboardBridge"
#define CLIENT_IFACE "org.sailfishos.waydroid.keyboard.IKeyboardClient"

/* The input method's uid: Android's system uid */
#define ALLOWED_UID 1000

/* IKeyboardBridge transactions (AIDL: FIRST_CALL_TRANSACTION + index) */
enum {
    TX_SET_CLIENT = 1,
    TX_SHOW = 2,
    TX_HIDE = 3,
    TX_UPDATE_SURROUNDING = 4,
    TX_SET_AUDIO_MODE = 5,
};

/* IKeyboardClient transactions, oneway */
enum {
    TX_COMMIT_TEXT = 1,
    TX_SET_COMPOSING_TEXT = 2,
    TX_SEND_KEY = 3,
    TX_SET_KEYBOARD_HEIGHT = 4,
    TX_HIDDEN = 5,
    TX_SET_INTERACTIVE = 6,
};

/* AIDL exception codes in a reply */
#define EX_NONE 0
#define EX_SECURITY (-1)

struct bridge {
    BridgeCallbacks callbacks;
    void *data;
    GBinderServiceManager *sm;
    GBinderLocalObject *service;
    gulong presence_handler;
    gulong add_id;
    guint retry_id;
    GBinderRemoteObject *client_object;
    GBinderClient *client;
    gulong death_handler;
    /* The display's state for Android, -1 while not known */
    int interactive;
};

static void send_interactive(Bridge *bridge);

static void
drop_client(Bridge *bridge)
{
    if (!bridge->client)
        return;
    gbinder_remote_object_remove_handler(bridge->client_object, bridge->death_handler);
    gbinder_client_unref(bridge->client);
    gbinder_remote_object_unref(bridge->client_object);
    bridge->client = NULL;
    bridge->client_object = NULL;
    bridge->death_handler = 0;
}

static void
client_died(GBinderRemoteObject *object, void *data)
{
    Bridge *bridge = data;
    (void)object;
    g_message("The input method went away");
    drop_client(bridge);
    bridge->callbacks.client_gone(bridge->data);
}

static void
set_client(Bridge *bridge, GBinderRemoteObject *object)
{
    drop_client(bridge);
    if (!object)
        return;
    bridge->client_object = object;
    bridge->client = gbinder_client_new(object, CLIENT_IFACE);
    bridge->death_handler = gbinder_remote_object_add_death_handler(object, client_died, bridge);
    g_message("The input method connected");
    send_interactive(bridge);
}

static GBinderLocalReply *
reply_status(GBinderLocalObject *obj, gint32 exception)
{
    GBinderLocalReply *reply = gbinder_local_object_new_reply(obj);
    gbinder_local_reply_append_int32(reply, exception);
    if (exception == EX_SECURITY)
        gbinder_local_reply_append_string16(reply, "Only Android's system uid");
    return reply;
}

static GBinderLocalReply *
handle_transaction(GBinderLocalObject *obj, GBinderRemoteRequest *req, guint code,
                   guint flags, int *status, void *data)
{
    Bridge *bridge = data;
    GBinderReader reader;
    (void)flags;

    *status = GBINDER_STATUS_OK;
    if (g_strcmp0(gbinder_remote_request_interface(req), BRIDGE_IFACE)) {
        *status = GBINDER_STATUS_FAILED;
        return NULL;
    }
    if (gbinder_remote_request_sender_euid(req) != ALLOWED_UID) {
        g_warning("Refused a request from uid %u", gbinder_remote_request_sender_euid(req));
        return reply_status(obj, EX_SECURITY);
    }

    gbinder_remote_request_init_reader(req, &reader);
    switch (code) {
    case TX_SET_CLIENT:
        set_client(bridge, gbinder_reader_read_object(&reader));
        break;
    case TX_SHOW: {
        MaliitField field = { 0 };
        gint32 b;
        gbinder_reader_read_int32(&reader, &field.content_type);
        gbinder_reader_read_int32(&reader, &field.enter_key_type);
        gbinder_reader_read_int32(&reader, &b);
        field.auto_capitalize = b != 0;
        gbinder_reader_read_int32(&reader, &b);
        field.prediction = b != 0;
        gbinder_reader_read_int32(&reader, &b);
        field.hidden_text = b != 0;
        char *text = gbinder_reader_read_string16(&reader);
        field.surrounding_text = text;
        gbinder_reader_read_int32(&reader, &field.cursor);
        bridge->callbacks.show(&field, bridge->data);
        g_free(text);
        break;
    }
    case TX_HIDE:
        bridge->callbacks.hide(bridge->data);
        break;
    case TX_UPDATE_SURROUNDING: {
        char *text = gbinder_reader_read_string16(&reader);
        gint32 cursor = 0;
        gbinder_reader_read_int32(&reader, &cursor);
        bridge->callbacks.update_surrounding(text, cursor, bridge->data);
        g_free(text);
        break;
    }
    case TX_SET_AUDIO_MODE: {
        gint32 mode = 0;
        gbinder_reader_read_int32(&reader, &mode);
        if (bridge->callbacks.audio_mode)
            bridge->callbacks.audio_mode(mode, bridge->data);
        break;
    }
    default:
        *status = GBINDER_STATUS_FAILED;
        return NULL;
    }
    return reply_status(obj, EX_NONE);
}

static void presence_changed(GBinderServiceManager *sm, void *data);

static gboolean
retry_add(gpointer data)
{
    Bridge *bridge = data;
    bridge->retry_id = 0;
    presence_changed(bridge->sm, bridge);
    return G_SOURCE_REMOVE;
}

static void
service_added(GBinderServiceManager *sm, int status, void *data)
{
    Bridge *bridge = data;
    (void)sm;
    bridge->add_id = 0;
    if (status) {
        /* e.g. Android's service manager is there but not serving yet */
        g_warning("Cannot add the service %s: %d, trying again", SERVICE_NAME, status);
        if (!bridge->retry_id)
            bridge->retry_id = g_timeout_add_seconds(2, retry_add, bridge);
    } else {
        g_message("Service %s added", SERVICE_NAME);
    }
}

/* Android's service manager came (container start): register again */
static void
presence_changed(GBinderServiceManager *sm, void *data)
{
    Bridge *bridge = data;
    if (!gbinder_servicemanager_is_present(sm)) {
        drop_client(bridge);
        return;
    }
    if (bridge->add_id)
        gbinder_servicemanager_cancel(sm, bridge->add_id);
    bridge->add_id = gbinder_servicemanager_add_service(sm, SERVICE_NAME, bridge->service,
                                                        service_added, bridge);
}

Bridge *
bridge_new(const char *device, const BridgeCallbacks *callbacks, void *data)
{
    GBinderServiceManager *sm = gbinder_servicemanager_new(device);
    if (!sm) {
        g_warning("No binder service manager on %s", device);
        return NULL;
    }
    Bridge *bridge = g_new0(Bridge, 1);
    bridge->interactive = -1;
    bridge->callbacks = *callbacks;
    bridge->data = data;
    bridge->sm = sm;
    bridge->service = gbinder_servicemanager_new_local_object(sm, BRIDGE_IFACE,
                                                              handle_transaction, bridge);
    bridge->presence_handler = gbinder_servicemanager_add_presence_handler(sm, presence_changed,
                                                                           bridge);
    presence_changed(sm, bridge);
    return bridge;
}

void
bridge_free(Bridge *bridge)
{
    if (!bridge)
        return;
    drop_client(bridge);
    if (bridge->add_id)
        gbinder_servicemanager_cancel(bridge->sm, bridge->add_id);
    if (bridge->retry_id)
        g_source_remove(bridge->retry_id);
    gbinder_servicemanager_remove_handler(bridge->sm, bridge->presence_handler);
    gbinder_local_object_drop(bridge->service);
    gbinder_servicemanager_unref(bridge->sm);
    g_free(bridge);
}

/* A oneway call on the input method */
static GBinderLocalRequest *
client_request(Bridge *bridge, GBinderWriter *writer)
{
    if (!bridge || !bridge->client)
        return NULL;
    GBinderLocalRequest *req = gbinder_client_new_request(bridge->client);
    gbinder_local_request_init_writer(req, writer);
    return req;
}

static void
client_send(Bridge *bridge, guint32 code, GBinderLocalRequest *req)
{
    gbinder_client_transact(bridge->client, code, GBINDER_TX_FLAG_ONEWAY, req, NULL, NULL, NULL);
    gbinder_local_request_unref(req);
}

void
bridge_commit_text(Bridge *bridge, const char *text, int replace_start, int replace_length)
{
    GBinderWriter writer;
    GBinderLocalRequest *req = client_request(bridge, &writer);
    if (!req)
        return;
    gbinder_writer_append_string16(&writer, text);
    gbinder_writer_append_int32(&writer, replace_start);
    gbinder_writer_append_int32(&writer, replace_length);
    client_send(bridge, TX_COMMIT_TEXT, req);
}

void
bridge_set_composing_text(Bridge *bridge, const char *text)
{
    GBinderWriter writer;
    GBinderLocalRequest *req = client_request(bridge, &writer);
    if (!req)
        return;
    gbinder_writer_append_string16(&writer, text);
    client_send(bridge, TX_SET_COMPOSING_TEXT, req);
}

void
bridge_send_key(Bridge *bridge, int qt_key)
{
    GBinderWriter writer;
    GBinderLocalRequest *req = client_request(bridge, &writer);
    if (!req)
        return;
    gbinder_writer_append_int32(&writer, qt_key);
    client_send(bridge, TX_SEND_KEY, req);
}

void
bridge_set_keyboard_height(Bridge *bridge, int height)
{
    GBinderWriter writer;
    GBinderLocalRequest *req = client_request(bridge, &writer);
    if (!req)
        return;
    gbinder_writer_append_int32(&writer, height);
    client_send(bridge, TX_SET_KEYBOARD_HEIGHT, req);
}

void
bridge_hidden(Bridge *bridge)
{
    GBinderWriter writer;
    GBinderLocalRequest *req = client_request(bridge, &writer);
    if (!req)
        return;
    client_send(bridge, TX_HIDDEN, req);
}

static void
send_interactive(Bridge *bridge)
{
    if (bridge->interactive < 0)
        return;
    GBinderWriter writer;
    GBinderLocalRequest *req = client_request(bridge, &writer);
    if (!req)
        return;
    gbinder_writer_append_int32(&writer, bridge->interactive);
    client_send(bridge, TX_SET_INTERACTIVE, req);
}

void
bridge_set_interactive(Bridge *bridge, int interactive)
{
    if (!bridge)
        return;
    bridge->interactive = interactive ? 1 : 0;
    send_interactive(bridge);
}
