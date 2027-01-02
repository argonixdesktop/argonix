# the windows of pretended Android programs, run.sh presses the keys. The screen is 1280x800
u=$(id -u tester); until pgrep -u tester -x Dock > /dev/null; do sleep .2; done; sleep 3; mkdir -p /run/argonix-android; chmod 777 /run/argonix-android
d=$(pgrep -xo Dock); e=$(tr '\0' '\n' < /proc/$d/environ | grep -E '^(WAYLAND_DISPLAY|XDG_|DBUS_|ARGON|HOME|PATH|LANG)')
as() { setpriv --reuid "$u" --regid "$u" --init-groups env -i $e "$@"; }
one() { as /out/client "$@" > /out/$1.txt 2>&1 & sleep 2; touch /out/$1.up; until [ -e /out/$1.end ]; do sleep .1; done; pkill -x client; sleep .6; }
touch /out/begun
if [ -e /out/only-minimize ]; then pkill -x Terminal; sleep .5; ( until [ -e /out/again ]; do sleep .1; done; pkill -USR1 -x client ) & one org.min 600 400 300 200 300 anew; echo done; exit; fi
if [ ! -e /out/keep-terminal ]; then pkill -x Terminal; sleep .5; one org.slow 600 400 300 200 2500; one org.anew 600 400 300 200 300 anew; one com.android.vending 420 600 400 80 200; else ( until [ -e /out/again ]; do sleep .1; done; pkill -USR1 -x client ) & one org.two 600 400 300 200 300 anew; fi
echo done
