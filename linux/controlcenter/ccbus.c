// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Called on a worker only while the panel is open. Never activate missing services.
#include "ccbus.h"
#include <gio/gio.h>
#define NM "org.freedesktop.NetworkManager"
#define ROOT "/org/freedesktop/NetworkManager"
#define PLAYER "org.mpris.MediaPlayer2.Player"
#define MEDIA "/org/mpris/MediaPlayer2"
#define COPY(dst, src) g_strlcpy(dst, src, sizeof(dst))

static GVariant *call(GDBusConnection *bus, const char *name, const char *path, const char *iface, const char *method, GVariant *args,
                      const char *type)
{
    return g_dbus_connection_call_sync(bus, name, path, iface, method, args, G_VARIANT_TYPE(type), G_DBUS_CALL_FLAGS_NO_AUTO_START,
                                       500, NULL, NULL);
}

static GVariant *properties(GDBusConnection *bus, const char *name, const char *path, const char *iface)
{
    g_autoptr(GVariant) reply =
        call(bus, name, path, "org.freedesktop.DBus.Properties", "GetAll", g_variant_new("(s)", iface), "(a{sv})");
    return reply ? g_variant_get_child_value(reply, 0) : NULL;
}

static void bluetooth(GDBusConnection *bus, CCState *s)
{
    g_autoptr(GVariant) reply =
        call(bus, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL, "(a{oa{sa{sv}}})");
    if (!reply)
        return;
    g_autoptr(GVariant) objects = g_variant_get_child_value(reply, 0);
    for (int pass = 0; pass < 2; pass++) {
        GVariantIter it;
        GVariant *interfaces;
        const char *path;
        g_variant_iter_init(&it, objects);
        while (g_variant_iter_next(&it, "{&o@a{sa{sv}}}", &path, &interfaces)) {
            g_autoptr(GVariant) props =
                g_variant_lookup_value(interfaces, pass ? "org.bluez.Device1" : "org.bluez.Adapter1", G_VARIANT_TYPE("a{sv}"));
            g_variant_unref(interfaces);
            if (!props)
                continue;
            if (!pass && !*s->adapter && g_variant_lookup(props, "Powered", "b", &s->powered))
                COPY(s->adapter, path);
            const char *adapter, *alias;
            gboolean connected;
            if (pass && g_variant_lookup(props, "Adapter", "&o", &adapter) && !strcmp(adapter, s->adapter) &&
                g_variant_lookup(props, "Connected", "b", &connected) && connected && g_variant_lookup(props, "Alias", "&s", &alias)) {
                COPY(s->device, alias);
                return;
            }
        }
    }
}

static void wired(GDBusConnection *bus, CCState *s)
{
    g_autoptr(GVariant) reply = call(bus, NM, ROOT, NM, "GetDevices", NULL, "(ao)");
    if (!reply)
        return;
    g_autoptr(GVariantIter) it = NULL;
    g_variant_get(reply, "(ao)", &it);
    const char *path;
    while (g_variant_iter_next(it, "&o", &path)) {
        g_autoptr(GVariant) props = properties(bus, NM, path, NM ".Device");
        guint type, state;
        if (!props || !g_variant_lookup(props, "DeviceType", "u", &type) || type != 1 ||
            !g_variant_lookup(props, "State", "u", &state))
            continue;
        COPY(s->wired, path);
        s->connected = state == 100;
        g_autoptr(GVariant) profiles = g_variant_lookup_value(props, "AvailableConnections", G_VARIANT_TYPE("ao"));
        if (profiles && g_variant_n_children(profiles) == 1) {
            const char *profile;
            g_variant_get_child(profiles, 0, "&o", &profile);
            COPY(s->profile, profile);
        }
        return;
    }
}

static void players(GDBusConnection *bus, CCState *s)
{
    g_autoptr(GVariant) names =
        call(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames", NULL, "(as)");
    if (!names)
        return;
    g_autoptr(GVariantIter) it = NULL;
    g_variant_get(names, "(as)", &it);
    const char *name, *status, *text;
    while (g_variant_iter_next(it, "&s", &name)) {
        if (!g_str_has_prefix(name, "org.mpris.MediaPlayer2."))
            continue;
        g_autoptr(GVariant) props = properties(bus, name, MEDIA, PLAYER);
        if (!props || !g_variant_lookup(props, "PlaybackStatus", "&s", &status))
            continue;
        int playing = !strcmp(status, "Playing");
        if (!playing && *s->player)
            continue;
        COPY(s->player, name);
        s->playing = playing;
        *s->title = *s->artist = 0;
        g_autoptr(GVariant) meta = g_variant_lookup_value(props, "Metadata", G_VARIANT_TYPE("a{sv}"));
        if (meta) {
            if (g_variant_lookup(meta, "xesam:title", "&s", &text))
                COPY(s->title, text);
            g_autoptr(GVariant) artists = g_variant_lookup_value(meta, "xesam:artist", G_VARIANT_TYPE("as"));
            if (artists && g_variant_n_children(artists)) {
                g_variant_get_child(artists, 0, "&s", &text);
                COPY(s->artist, text);
            }
        }
        if (playing)
            return;
    }
}

CCState CCUpdate(CCState old, enum CCCommand command)
{
    CCState s = {0};
    g_autoptr(GDBusConnection) system = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    g_autoptr(GDBusConnection) session = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    g_autoptr(GVariant) result = NULL;
    if (system) {
        if (command == Bluetooth && *old.adapter)
            result = call(system, "org.bluez", old.adapter, "org.freedesktop.DBus.Properties", "Set",
                          g_variant_new("(ssv)", "org.bluez.Adapter1", "Powered", g_variant_new_boolean(!old.powered)), "()");
        if (command == Ethernet && *old.wired) {
            if (old.connected)
                result = call(system, NM, old.wired, NM ".Device", "Disconnect", NULL, "()");
            else if (*old.profile)
                result = call(system, NM, ROOT, NM, "ActivateConnection", g_variant_new("(ooo)", old.profile, old.wired, "/"), "(o)");
        }
        bluetooth(system, &s);
        wired(system, &s);
    }
    if (session) {
        const char *methods[] = {"Previous", "PlayPause", "Next"};
        if (command >= Previous && command <= Next && *old.player)
            result = call(session, old.player, MEDIA, PLAYER, methods[command - Previous], NULL, "()");
        players(session, &s);
    }
    return s;
}
