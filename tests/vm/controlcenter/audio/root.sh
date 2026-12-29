# Guest only. A virtual PipeWire sink exercises the actual audio API without speakers.
while ! pgrep -x Terminal >/dev/null; do sleep .2; done
exec setpriv --reuid=1000 --regid=1000 --clear-groups env HOME=/home/tester XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus bash -s <<'GUEST'
pipewire &
sleep 1
wireplumber &
pipewire-pulse &
sleep 3
pactl load-module module-null-sink sink_name=argon_test sink_properties=device.description=ArgonTest
pactl set-default-sink argon_test
pactl set-sink-volume argon_test 55%
sleep 2
pactl list short sinks
echo done
pactl subscribe | while read -r event; do
    case $event in *"on sink "*) pactl get-sink-volume argon_test ;; esac
done
GUEST
