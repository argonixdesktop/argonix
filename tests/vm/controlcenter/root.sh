# Run a minimal player as the guest desktop user on its private session bus.
while ! pgrep -x Terminal >/dev/null; do sleep .2; done
if test -f /out/bluez.py; then python3 -u /out/bluez.py & fi
sleep 2
exec setpriv --reuid=1000 --regid=1000 --clear-groups env DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus python3 -u - <<'PY'
from gi.repository import Gio, GLib

bus = Gio.bus_get_sync(Gio.BusType.SESSION)
info = Gio.DBusNodeInfo.new_for_xml("""
<node><interface name="org.mpris.MediaPlayer2.Player">
<method name="Previous"/><method name="Next"/><method name="PlayPause"/>
<property name="PlaybackStatus" type="s" access="read"/>
<property name="Metadata" type="a{sv}" access="read"/>
</interface></node>""")
playing = True

def read(bus, sender, path, interface, name):
    if name == "PlaybackStatus":
        return GLib.Variant("s", "Playing" if playing else "Paused")
    return GLib.Variant("a{sv}", {"xesam:title": GLib.Variant("s", "Northern Lights over the Long Cold Harbour"),
                                    "xesam:artist": GLib.Variant("as", ["Argon Test Player"])})

def action(bus, sender, path, interface, method, args, invocation):
    global playing
    print(method)
    if method == "PlayPause":
        playing = not playing
    invocation.return_value(None)

bus.register_object("/org/mpris/MediaPlayer2", info.interfaces[0], action, read, None)
Gio.bus_own_name_on_connection(bus, "org.mpris.MediaPlayer2.ArgonTest", Gio.BusNameOwnerFlags.NONE,
                               lambda *_: print("done"), None)
GLib.MainLoop().run()
PY
