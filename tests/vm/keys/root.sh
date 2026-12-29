# volume and keyboard light keys, from a virtual keyboard. Runs as root beside the session with run.py --gl --systemd --file,
# results in /out/root.log, pictures of the level beside it. Takes 25 s
modprobe uinput; modprobe uleds
cat > /tmp/keys.py <<'P'
import fcntl, os, struct, sys, time
f = os.open('/dev/uinput', os.O_WRONLY)
fcntl.ioctl(f, 0x40045564, 1)
for k in range(1, 249): fcntl.ioctl(f, 0x40045565, k)
os.write(f, struct.pack('80sHHHHI', b'Test keys', 3, 1, 1, 1, 0) + bytes(4 * 64 * 4))
fcntl.ioctl(f, 0x5501)
led = os.open('/dev/uleds', os.O_RDWR); os.write(led, struct.pack('64si', b'test::kbd_backlight', 3))
def ev(t, c, v): os.write(f, struct.pack('llHHi', 0, 0, t, c, v))
def key(c, held=.05):
    ev(1, c, 1); ev(0, 0, 0); time.sleep(held); ev(1, c, 0); ev(0, 0, 0); time.sleep(.1)
for line in sys.stdin:
    a = line.split(); key(int(a[0]), float(a[1]) if len(a) > 1 else .05); print('ok', flush=True)
P
coproc K { python3 /tmp/keys.py; }
press() { echo "$*" >&${K[1]}; read -r _ <&${K[0]}; sleep .3; }
as() { runuser -u tester -- env XDG_RUNTIME_DIR=/run/user/1000 "$@" 2> /dev/null; }
vol() { as wpctl get-volume @DEFAULT_AUDIO_SINK@; }
shot() { touch /out/$1.want; for i in $(seq 40); do [ -e /out/$1.png ] && break; sleep .05; done; }
check() { eval "$2" && echo "PASS: $1" || echo "FAIL: $1 ($(vol), light $(cat /sys/class/leds/test::kbd_backlight/brightness))"; }
while ! pgrep -x MenuBar > /dev/null; do sleep .2; done; sleep 4
as pipewire & sleep .7; as wireplumber & as pipewire-pulse & sleep 1.5
as pw-cli create-node adapter '{ factory.name=support.null-audio-sink node.name=test media.class=Audio/Sink object.linger=true audio.position=[FL FR] }' > /dev/null; sleep 1.5
as wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.5; as wpctl set-mute @DEFAULT_AUDIO_SINK@ 0; echo "start: $(vol)"
a=$(vol); press 115; press 115; b=$(vol); shot up; check "louder" '[[ "$b" > "$a" ]]'; echo "$b"
press 114 1.2; c=$(vol); check "a held key goes on" 'awk -v b="${b#* }" -v c="${c#* }" "BEGIN{exit !(b - c > .3)}"'; echo "$c"
press 113; shot mute; check "mute" '[[ "$(vol)" == *MUTED* ]]'
press 113; check "and back" '[[ "$(vol)" != *MUTED* ]]'
press 230; shot light; check "keyboard light up" '[ $(cat /sys/class/leds/test::kbd_backlight/brightness) = 1 ]'
press 229; check "keyboard light down" '[ $(cat /sys/class/leds/test::kbd_backlight/brightness) = 0 ]'
sleep 3; shot gone; echo done
