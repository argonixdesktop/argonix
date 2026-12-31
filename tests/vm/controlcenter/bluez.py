# Guest-only BlueZ adapter and a connected headset.
from gi.repository import Gio, GLib

bus = Gio.bus_get_sync(Gio.BusType.SYSTEM)
adapter = "/org/bluez/hci0"
interface = "org.bluez.Adapter1"
powered = True
info = Gio.DBusNodeInfo.new_for_xml("""
<node><interface name="org.freedesktop.DBus.ObjectManager">
<method name="GetManagedObjects"><arg direction="out" type="a{oa{sa{sv}}}"/></method>
</interface><interface name="org.bluez.Adapter1">
<property name="Powered" type="b" access="readwrite"/>
</interface></node>""")

def objects(bus, sender, path, iface, method, args, invocation):
    devices = {
        adapter: {interface: {"Powered": GLib.Variant("b", powered)}},
        adapter + "/dev_01": {"org.bluez.Device1": {
            "Alias": GLib.Variant("s", "Xbox Wireless Controller"),
            "Connected": GLib.Variant("b", powered),
            "Adapter": GLib.Variant("o", adapter)}}}
    invocation.return_value(GLib.Variant("(a{oa{sa{sv}}})", (devices,)))

def write(bus, sender, path, iface, prop, value):
    global powered
    powered = value.unpack()
    print("Powered", powered)
    return True

bus.register_object("/", info.interfaces[0], objects, None, None)
bus.register_object(adapter, info.interfaces[1], None, lambda *_: GLib.Variant("b", powered), write)
Gio.bus_own_name_on_connection(bus, "org.bluez", Gio.BusNameOwnerFlags.NONE,
                               lambda *_: print("adapter ready"), None)
GLib.MainLoop().run()
