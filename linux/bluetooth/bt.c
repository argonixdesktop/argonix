// bt.c - see bt.h. One thread with its own GLib loop does all the talking, callers get copies
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "bt.h"
#include "rfkill.h"
#include <gio/gio.h>
#include <stdlib.h>
#include <string.h>

#define BLUEZ "org.bluez"
#define AGENT "/org/argonix/bluetooth/agent"
#define COPY(to, from) g_strlcpy(to, from, sizeof(to))

static GMutex lock;
static BTState now;
static GMainContext *context;
static GDBusConnection *bus;
static void (*tell)(void);
static void (*question)(int, const char *, const char *);
static GDBusMethodInvocation *waiting;
static int waiting_kind;
static guint pending;
static gboolean want_scan;

static void refresh_soon(void);
static void discover(gboolean on);

static void failed(const char *why)
{
    g_mutex_lock(&lock);
    COPY(now.error, why ? why : "");
    g_mutex_unlock(&lock);
    tell();
}

static void busy(const char *path)
{
    g_mutex_lock(&lock);
    COPY(now.busy, path ? path : "");
    if (path)
        now.error[0] = 0;
    g_mutex_unlock(&lock);
    tell();
}

static int order(const void *a, const void *b)
{
    const BTDevice *x = a, *y = b;

    if (x->connected != y->connected)
        return y->connected - x->connected;
    if (x->paired != y->paired)
        return y->paired - x->paired;
    return g_ascii_strcasecmp(x->name, y->name);
}

static void got_objects(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(bus, result, NULL);
    BTState *s = g_new0(BTState, 1);

    if (reply) {
        g_autoptr(GVariant) objects = g_variant_get_child_value(reply, 0);

        s->service = 1;
        for (int pass = 0; pass < 2; pass++) {
            GVariantIter it;
            GVariant *interfaces;
            const char *path, *text;

            g_variant_iter_init(&it, objects);
            while (g_variant_iter_next(&it, "{&o@a{sa{sv}}}", &path, &interfaces)) {
                g_autoptr(GVariant) all = interfaces;
                g_autoptr(GVariant) p = g_variant_lookup_value(all, pass ? BLUEZ ".Device1" : BLUEZ ".Adapter1", G_VARIANT_TYPE("a{sv}"));
                gboolean flag;

                if (!p)
                    continue;
                if (!pass) {
                    if (s->present)
                        continue;
                    s->present = 1;
                    COPY(s->adapter, path);
                    if (g_variant_lookup(p, "Alias", "&s", &text))
                        COPY(s->name, text);
                    s->powered = g_variant_lookup(p, "Powered", "b", &flag) && flag;
                    s->discovering = g_variant_lookup(p, "Discovering", "b", &flag) && flag;
                    continue;
                }
                if (s->count == BT_MAX || !g_variant_lookup(p, "Adapter", "&o", &text) || strcmp(text, s->adapter) != 0)
                    continue;
                BTDevice *d = &s->devices[s->count];
                gint16 rssi = 0;
                guint8 level;

                COPY(d->path, path);
                if (g_variant_lookup(p, "Address", "&s", &text))
                    COPY(d->address, text);
                if (g_variant_lookup(p, "Alias", "&s", &text))
                    COPY(d->name, text);
                d->named = g_variant_lookup(p, "Name", "&s", &text);
                if (g_variant_lookup(p, "Icon", "&s", &text))
                    COPY(d->icon, text);
                d->paired = g_variant_lookup(p, "Paired", "b", &flag) && flag;
                d->connected = g_variant_lookup(p, "Connected", "b", &flag) && flag;
                g_variant_lookup(p, "RSSI", "n", &rssi);
                d->rssi = rssi;
                d->battery = -1;
                g_autoptr(GVariant) battery = g_variant_lookup_value(all, BLUEZ ".Battery1", G_VARIANT_TYPE("a{sv}"));
                if (battery && g_variant_lookup(battery, "Percentage", "y", &level))
                    d->battery = level;
                // only an address, far away or gone: nobody could tell what it is
                if (d->paired || d->connected || d->named)
                    s->count++;
            }
        }
        qsort(s->devices, s->count, sizeof(BTDevice), order);
    }
    // asked for before there was an adapter that is on
    gboolean start = want_scan && s->powered && !now.powered;
    g_mutex_lock(&lock);
    COPY(s->busy, now.busy);
    COPY(s->error, now.error);
    now = *s;
    g_mutex_unlock(&lock);
    g_free(s);
    if (start)
        discover(TRUE);
    tell();
}

static gboolean refresh(gpointer data)
{
    pending = 0;
    g_dbus_connection_call(bus, BLUEZ, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL,
                           G_VARIANT_TYPE("(a{oa{sa{sv}}})"), G_DBUS_CALL_FLAGS_NONE, 4000, NULL, got_objects, NULL);
    return G_SOURCE_REMOVE;
}

// a scan changes signal strengths many times a second, once in a while is enough to look
static void refresh_soon(void)
{
    GSource *s;

    if (pending)
        return;
    s = g_timeout_source_new(200);
    g_source_set_callback(s, refresh, NULL, NULL);
    pending = g_source_attach(s, context);
    g_source_unref(s);
}

static void changed(GDBusConnection *b, const char *sender, const char *path, const char *iface, const char *signal, GVariant *args, gpointer data)
{
    refresh_soon();
}

// BlueZ's names for what went wrong say little, these are the ones people meet
static const char *reason(GError *e)
{
    const char *m = e->message;

    if (strstr(m, "AuthenticationFailed") || strstr(m, "Authentication Failed") || strstr(m, "AuthenticationRejected"))
        return "The device did not accept the code.";
    if (strstr(m, "AuthenticationCanceled") || strstr(m, "Authentication Canceled"))
        return "Pairing was cancelled.";
    if (strstr(m, "page-timeout") || strstr(m, "Page Timeout") || strstr(m, "Host is down") || strstr(m, "Timeout") || strstr(m, "timed out"))
        return "The device did not answer. Is it switched on and near?";
    if (strstr(m, "profile-unavailable"))
        return "The device offers nothing this computer can use.";
    if (strstr(m, "Blocked") || strstr(m, "rfkill"))
        return "Bluetooth is switched off by airplane mode or a key.";
    g_dbus_error_strip_remote_error(e);
    return e->message;
}

static void device_done(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(bus, result, &error);

    busy(NULL);
    if (error && !strstr(error->message, "AlreadyConnected"))
        failed(reason(error));
    refresh_soon();
}

static void device_call(const char *path, const char *method, GAsyncReadyCallback done)
{
    g_dbus_connection_call(bus, BLUEZ, path, BLUEZ ".Device1", method, NULL, NULL, G_DBUS_CALL_FLAGS_NONE, 60000, NULL, done, g_strdup(path));
}

static void paired(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autofree char *path = data;
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(bus, result, &error);

    question(BT_ASK_OVER, "", "");
    if (error && !strstr(error->message, "AlreadyExists")) {
        busy(NULL);
        failed(reason(error));
        return;
    }
    // trusted, so it may come back on its own the next time
    g_dbus_connection_call(bus, BLUEZ, path, "org.freedesktop.DBus.Properties", "Set",
                           g_variant_new("(ssv)", BLUEZ ".Device1", "Trusted", g_variant_new_boolean(TRUE)), NULL, 0, 4000, NULL, NULL, NULL);
    device_call(path, "Connect", device_done);
}

static void quiet_done(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(bus, result, NULL);
    refresh_soon();
}

static void power_done(GObject *source, GAsyncResult *result, gpointer data)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(bus, result, &error);

    if (error)
        failed(reason(error));
    refresh_soon();
}

typedef struct { char what; char *text; int yes; } Job;

static void discover(gboolean on)
{
    if (!now.present || !now.powered)
        return;
    g_dbus_connection_call(bus, BLUEZ, now.adapter, BLUEZ ".Adapter1", on ? "StartDiscovery" : "StopDiscovery", NULL, NULL, 0, 4000, NULL, quiet_done, NULL);
}

static gboolean scan_later(gpointer data)
{
    if (want_scan)
        discover(TRUE);
    return G_SOURCE_REMOVE;
}

static void answer(int yes, const char *text)
{
    GDBusMethodInvocation *call = waiting;

    waiting = NULL;
    if (!call)
        return;
    if (!yes)
        g_dbus_method_invocation_return_dbus_error(call, BLUEZ ".Error.Rejected", "Rejected");
    else if (waiting_kind == BT_ASK_PIN)
        g_dbus_method_invocation_return_value(call, g_variant_new("(s)", text ? text : ""));
    else if (waiting_kind == BT_ASK_PASSKEY)
        g_dbus_method_invocation_return_value(call, g_variant_new("(u)", (guint32)strtoul(text ? text : "0", NULL, 10)));
    else
        g_dbus_method_invocation_return_value(call, NULL);
}

static gboolean work(gpointer data)
{
    Job *j = data;

    switch (bus ? j->what : 0) {
    case 'p':
        // airplane mode holds the adapter down, turning it on is meant to undo that
        if (j->yes)
            RKSet(RK_BLUETOOTH, 0);
        if (now.present)
            g_dbus_connection_call(bus, BLUEZ, now.adapter, "org.freedesktop.DBus.Properties", "Set",
                                   g_variant_new("(ssv)", BLUEZ ".Adapter1", "Powered", g_variant_new_boolean(j->yes)), NULL, 0, 8000, NULL, power_done, NULL);
        if (j->yes && want_scan) {
            GSource *s = g_timeout_source_new(1500);
            g_source_set_callback(s, scan_later, NULL, NULL);
            g_source_attach(s, context);
            g_source_unref(s);
        }
        break;
    case 's':
        want_scan = j->yes;
        discover(j->yes);
        break;
    case 'c':
        busy(j->text);
        device_call(j->text, "Connect", device_done);
        break;
    case 'd':
        busy(j->text);
        device_call(j->text, "Disconnect", device_done);
        break;
    case '+':
        busy(j->text);
        device_call(j->text, "Pair", paired);
        break;
    case '-':
        g_dbus_connection_call(bus, BLUEZ, now.adapter, BLUEZ ".Adapter1", "RemoveDevice", g_variant_new("(o)", j->text), NULL, 0, 8000, NULL, quiet_done, NULL);
        break;
    case 'a':
        answer(j->yes, j->text);
        break;
    }
    g_free(j->text);
    g_free(j);
    return G_SOURCE_REMOVE;
}

static void post(char what, const char *text, int yes)
{
    Job *j = g_new0(Job, 1);

    j->what = what;
    j->text = g_strdup(text);
    j->yes = yes;
    g_main_context_invoke(context, work, j);
}

void BTPower(int on) { post('p', NULL, on); }
void BTScan(int on) { post('s', NULL, on); }
void BTConnect(const char *path) { post('c', path, 1); }
void BTDisconnect(const char *path) { post('d', path, 1); }
void BTPair(const char *path) { post('+', path, 1); }
void BTForget(const char *path) { post('-', path, 1); }
void BTAnswer(int yes, const char *text) { post('a', text, yes); }

void BTCopy(BTState *state)
{
    g_mutex_lock(&lock);
    *state = now;
    g_mutex_unlock(&lock);
}

// ---- the agent: BlueZ calls it while a device pairs

static const char agent_xml[] =
    "<node><interface name='org.bluez.Agent1'><method name='Release'/>"
    "<method name='RequestPinCode'><arg type='o' direction='in'/><arg type='s' direction='out'/></method>"
    "<method name='DisplayPinCode'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
    "<method name='RequestPasskey'><arg type='o' direction='in'/><arg type='u' direction='out'/></method>"
    "<method name='DisplayPasskey'><arg type='o' direction='in'/><arg type='u' direction='in'/><arg type='q' direction='in'/></method>"
    "<method name='RequestConfirmation'><arg type='o' direction='in'/><arg type='u' direction='in'/></method>"
    "<method name='RequestAuthorization'><arg type='o' direction='in'/></method>"
    "<method name='AuthorizeService'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
    "<method name='Cancel'/></interface></node>";

static void ask(int kind, const char *path, const char *code, GDBusMethodInvocation *call)
{
    char name[256] = "";

    g_mutex_lock(&lock);
    for (int i = 0; i < now.count; i++)
        if (strcmp(now.devices[i].path, path) == 0)
            COPY(name, now.devices[i].name);
    g_mutex_unlock(&lock);
    if (call) {
        answer(0, NULL);
        waiting = call;
        waiting_kind = kind;
    }
    question(kind, name, code);
}

static void agent_call(GDBusConnection *b, const char *sender, const char *object, const char *iface, const char *method, GVariant *args,
                       GDBusMethodInvocation *call, gpointer data)
{
    const char *path = "", *text;
    char code[16] = "";
    guint32 number;

    if (g_variant_n_children(args) > 0)
        g_variant_get_child(args, 0, "&o", &path);
    if (strcmp(method, "RequestPinCode") == 0) {
        ask(BT_ASK_PIN, path, "", call);
    } else if (strcmp(method, "RequestPasskey") == 0) {
        ask(BT_ASK_PASSKEY, path, "", call);
    } else if (strcmp(method, "RequestConfirmation") == 0) {
        g_variant_get_child(args, 1, "u", &number);
        g_snprintf(code, sizeof(code), "%06u", number);
        ask(BT_ASK_CONFIRM, path, code, call);
    } else if (strcmp(method, "RequestAuthorization") == 0) {
        ask(BT_ASK_ALLOW, path, "", call);
    } else if (strcmp(method, "DisplayPinCode") == 0) {
        g_variant_get_child(args, 1, "&s", &text);
        ask(BT_SHOW_CODE, path, text, NULL);
        g_dbus_method_invocation_return_value(call, NULL);
    } else if (strcmp(method, "DisplayPasskey") == 0) {
        g_variant_get_child(args, 1, "u", &number);
        g_snprintf(code, sizeof(code), "%06u", number);
        ask(BT_SHOW_CODE, path, code, NULL);
        g_dbus_method_invocation_return_value(call, NULL);
    } else if (strcmp(method, "AuthorizeService") == 0) {
        // only a device that was paired gets this far
        g_dbus_method_invocation_return_value(call, NULL);
    } else {
        if (waiting) {
            g_object_unref(waiting);
            waiting = NULL;
        }
        question(BT_ASK_OVER, "", "");
        g_dbus_method_invocation_return_value(call, NULL);
    }
}

static void appeared(GDBusConnection *b, const char *name, const char *owner, gpointer data)
{
    // for what this program pairs itself, so no other agent is pushed aside
    g_dbus_connection_call(bus, BLUEZ, "/org/bluez", BLUEZ ".AgentManager1", "RegisterAgent", g_variant_new("(os)", AGENT, "KeyboardDisplay"),
                           NULL, 0, 4000, NULL, NULL, NULL);
    refresh_soon();
}

static void vanished(GDBusConnection *b, const char *name, gpointer data)
{
    refresh_soon();
}

static gpointer run(gpointer data)
{
    static const GDBusInterfaceVTable table = { .method_call = agent_call };
    g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(agent_xml, NULL);

    g_main_context_push_thread_default(context);
    if ((bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL)) == NULL) {
        tell();
        return NULL;
    }
    g_dbus_connection_set_exit_on_close(bus, FALSE);
    g_dbus_connection_register_object(bus, AGENT, node->interfaces[0], &table, NULL, NULL, NULL);
    g_dbus_connection_signal_subscribe(bus, BLUEZ, NULL, NULL, NULL, NULL, 0, changed, NULL, NULL);
    g_bus_watch_name_on_connection(bus, BLUEZ, G_BUS_NAME_WATCHER_FLAGS_AUTO_START, appeared, vanished, NULL, NULL);
    g_main_loop_run(g_main_loop_new(context, FALSE));
    return NULL;
}

void BTStart(void (*on_change)(void), void (*on_ask)(int, const char *, const char *))
{
    if (context)
        return;
    tell = on_change;
    question = on_ask;
    context = g_main_context_new();
    g_thread_unref(g_thread_new("bluetooth", run, NULL));
}
