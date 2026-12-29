// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <gio/gio.h>
static const char *xml = "<node><interface name='org.freedesktop.DBus.ObjectManager'><method name='GetManagedObjects'><arg type='a{oa{sa{sv}}}' direction='out'/></method></interface></node>",
 *xml2 = "<node><interface name='org.bluez.Adapter1'><method name='StartDiscovery'/><method name='StopDiscovery'/><method name='SetDiscoveryFilter'><arg type='a{sv}' direction='in'/></method></interface></node>",
 *xml3 = "<node><interface name='org.bluez.AgentManager1'><method name='RegisterAgent'><arg type='o' direction='in'/><arg type='s' direction='in'/></method><method name='RequestDefaultAgent'><arg type='o' direction='in'/></method></interface></node>";
static void call(GDBusConnection *c, const char *s, const char *p, const char *i, const char *m, GVariant *a, GDBusMethodInvocation *inv, gpointer d) { g_print("%s\n", m);
 if (g_str_equal(m, "GetManagedObjects")) g_dbus_method_invocation_return_value(inv, g_variant_new_parsed("({@o '/org/bluez/hci0': {'org.bluez.Adapter1': {'Alias': <'argonix'>, 'Powered': <true>, 'Discovering': <true>}}, @o '/org/bluez/hci0/dev_1': {'org.bluez.Device1': {'Adapter': <@o '/org/bluez/hci0'>, 'Address': <'11:22:33:44:55:66'>, 'Alias': <'Studio Headphones'>, 'Name': <'Studio Headphones'>, 'Icon': <'audio-headphones'>, 'Paired': <true>, 'Connected': <true>}}},)"));
 else g_dbus_method_invocation_return_value(inv, NULL); }
static const GDBusInterfaceVTable v = { call };
static void reg(GDBusConnection *c, const char *p, const char *x) { g_dbus_connection_register_object(c, p, g_dbus_node_info_new_for_xml(x, NULL)->interfaces[0], &v, NULL, NULL, NULL); }
int main(void) { GDBusConnection *c = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL); reg(c, "/", xml); reg(c, "/org/bluez/hci0", xml2); reg(c, "/org/bluez", xml3); g_bus_own_name_on_connection(c, "org.bluez", 0, NULL, NULL, NULL, NULL); g_main_loop_run(g_main_loop_new(NULL, 0)); }
