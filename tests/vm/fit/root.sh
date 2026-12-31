# every window that opens is all on the screen, whatever size it wants. The screen is 1280x800. screen.py looks at the pictures. Runs with run.sh
u=$(id -u tester); until pgrep -u tester -x Dock > /dev/null; do sleep .2; done; sleep 3; pkill -x Terminal; sleep .5
d=$(pgrep -xo Dock); e=$(tr '\0' '\n' < /proc/$d/environ | grep -E '^(WAYLAND_DISPLAY|DISPLAY|XAUTHORITY|XDG_|DBUS_|ARGON|HOME|PATH|LANG|FONTCONFIG|LD_)'); . /run/user/$u/argon/display; [ -n "${DISPLAY:-}" ] && e="$e DISPLAY=$DISPLAY"
as() { setpriv --reuid "$u" --regid "$u" --init-groups env -i $e "$@"; }
shot() { sleep ${2:-1.2}; touch /out/$1.want; for i in $(seq 40); do [ -e /out/$1.png ] && break; sleep .1; done; }
wl() { L=/out/$1.txt; mkfifo /tmp/$1.in; as /out/client "$@" < /tmp/$1.in > $L 2>&1 & exec 5<> /tmp/$1.in; shot $1; }
x() { as /out/x11 "$@" > /out/$1.txt 2>&1 & shot $1 1.8; pkill -x x11; sleep .4; }
no() { exec 5>&-; pkill -x client; sleep .4; }
wl big 2400 1500; no; wl bigstrip 2400 1500 strip; no; wl tall 700 725 strip; no; wl usual 500 400 strip; no
wl grown 500 400 strip; echo 'grow 1900 1200' >&5; sleep .5; shot grown2; no
x xbig 0 0 2400 1500; x xedge 1000 500 600 400; x xownbig 200 100 2400 1500 own; x xownedge 1000 600 600 400 own
mkdir -p /tmp/big.app/Contents/MacOS; cp /out/big /tmp/big.app/Contents/MacOS/; chmod -R a+rx /tmp/big.app; as env LD_LIBRARY_PATH=/argon/lib:/argon/objc/lib /tmp/big.app/Contents/MacOS/big > /out/appkit.txt 2>&1 & shot appkit 2.5; echo done
