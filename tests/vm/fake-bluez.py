#!/usr/bin/env python3
# A stand-in for BlueZ in the test VM: an adapter, headphones that are paired, a keyboard that asks to compare a code.
# Every call is printed. Run it as root, it takes the name org.bluez
import gi
gi.require_version('Gio', '2.0')
from gi.repository import Gio, GLib
V = GLib.Variant
A = '/org/bluez/hci0'
dev = lambda mac: f'{A}/dev_{mac.replace(":", "_")}'
def device(mac, name, icon, paired=False, connected=False):
    return {'org.bluez.Device1': {'Adapter': V('o', A), 'Address': V('s', mac), 'Alias': V('s', name), 'Name': V('s', name), 'Icon': V('s', icon),
                                  'Paired': V('b', paired), 'Connected': V('b', connected), 'Trusted': V('b', paired), 'RSSI': V('n', -50)}}
objects = {A: {'org.bluez.Adapter1': {'Alias': V('s', 'argonix'), 'Powered': V('b', True), 'Discovering': V('b', False)}},
           dev('11:22:33:44:55:66'): {**device('11:22:33:44:55:66', 'Studio Headphones', 'audio-headphones', True, True), 'org.bluez.Battery1': {'Percentage': V('y', 80)}},
           dev('11:22:33:44:55:67'): device('11:22:33:44:55:67', 'Travel Mouse', 'input-mouse', True)}
found = {dev('AA:22:33:44:55:01'): device('AA:22:33:44:55:01', 'Desk Keyboard', 'input-keyboard'), dev('AA:22:33:44:55:02'): device('AA:22:33:44:55:02', 'Living Room Speaker', 'audio-card'),
         dev('AA:22:33:44:55:03'): device('AA:22:33:44:55:03', 'Phone', 'phone')}
xml = '''<node><interface name="org.freedesktop.DBus.ObjectManager"><method name="GetManagedObjects"><arg type="a{oa{sa{sv}}}" direction="out"/></method></interface>
<interface name="org.bluez.AgentManager1"><method name="RegisterAgent"><arg type="o" direction="in"/><arg type="s" direction="in"/></method></interface>
<interface name="org.bluez.Adapter1"><method name="StartDiscovery"/><method name="StopDiscovery"/><method name="RemoveDevice"><arg type="o" direction="in"/></method></interface>
<interface name="org.bluez.Device1"><method name="Connect"/><method name="Disconnect"/><method name="Pair"/></interface>
<interface name="org.freedesktop.DBus.Properties"><method name="Set"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/></method></interface></node>'''
info = {i.name: i for i in Gio.DBusNodeInfo.new_for_xml(xml).interfaces}
agent = None
def changed(path): bus.emit_signal(None, path, 'org.freedesktop.DBus.Properties', 'PropertiesChanged', V('(sa{sv}as)', ('org.bluez.Device1', {}, [])))
def put(path, iface, key, value): objects[path][iface][key] = value; changed(path)
def call(conn, sender, path, iface, method, args, inv):
    global agent
    a = args.unpack()
    if method != 'GetManagedObjects': print(path, method, a, flush=True)
    if method == 'GetManagedObjects': return inv.return_value(V('(a{oa{sa{sv}}})', (objects,)))
    if method == 'RegisterAgent': agent = (sender, a[0])
    if method == 'StartDiscovery':
        for p, d in found.items():
            if p not in objects: objects[p] = d; expose(p)
        changed(A)
    if method == 'RemoveDevice': objects.pop(a[0]); found.pop(a[0], None); changed(A)
    if method == 'Set' and a[1] in ('Powered', 'Trusted'): put(path, a[0], a[1], V('b', a[2]))
    if method in ('Connect', 'Disconnect'):
        GLib.timeout_add(800, lambda: (put(path, 'org.bluez.Device1', 'Connected', V('b', method == 'Connect')), inv.return_value(None)) and False); return
    if method == 'Pair':
        def answered(c, r):
            try: c.call_finish(r); put(path, 'org.bluez.Device1', 'Paired', V('b', True)); print('paired', flush=True); inv.return_value(None)
            except GLib.Error as e: print('refused', e.message, flush=True); inv.return_dbus_error('org.bluez.Error.AuthenticationFailed', 'Authentication Failed')
        return conn.call(agent[0], agent[1], 'org.bluez.Agent1', 'RequestConfirmation', V('(ou)', (path, 42871)), None, 0, 60000, None, answered)
    inv.return_value(None)
def expose(path):
    for i in ('org.bluez.Device1', 'org.freedesktop.DBus.Properties') if path != A else ('org.bluez.Adapter1', 'org.freedesktop.DBus.Properties'):
        bus.register_object(path, info[i], call, None, None)
bus = Gio.bus_get_sync(Gio.BusType.SYSTEM)
bus.register_object('/', info['org.freedesktop.DBus.ObjectManager'], call, None, None)
bus.register_object('/org/bluez', info['org.bluez.AgentManager1'], call, None, None)
for p in list(objects): expose(p)
Gio.bus_own_name_on_connection(bus, 'org.bluez', 0, None, None)
GLib.MainLoop().run()
