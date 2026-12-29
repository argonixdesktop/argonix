# a scale and a place for each of two displays, which must come back each time the compositor is started again
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 4
p=$(pgrep -n -x Terminal); export $(tr '\0' '\n' < /proc/$p/environ | grep -E "^(WAYLAND_DISPLAY|XDG_[A-Z_]*|HOME|DISPLAY|ARGON_[A-Z_]*)=")
uid=$(stat -c %u /proc/$p) gid=$(stat -c %g /proc/$p)
d() { setpriv --reuid=$uid --regid=$gid --clear-groups env LD_LIBRARY_PATH= /argon/bin/argon-displays "$@"; }
d Virtual-2 mode 1920x1080 scale 1 at -1920,0; d Virtual-1 scale 1.5; sleep 1
d > /tmp/before; cat /tmp/before
[ "$(grep -c 'scale 1.5 .*at 0,0\|scale 1 .*at -1920,0' /tmp/before)" = 2 ] && echo "PASS: set" || echo "FAIL: set"
for i in 1 2 3; do # after a fourth crash in a row the session gives up
    old=$(pgrep -x neuswc); kill -9 $old
    for j in $(seq 60); do
        sleep .2; new=$(pgrep -x neuswc)
        [ -n "$new" ] && [ "$new" != "$old" ] && pgrep -x Dock > /dev/null && break
    done
    sleep 2; d > /tmp/after 2>&1
    [ -s /tmp/after ] && cmp -s /tmp/before /tmp/after && echo "PASS: start $i has the same displays" || { echo "FAIL: start $i"; cat /tmp/after; }
done
n=$(grep -c "^neuswc: signal" /out/logs/neuswc.log)
[ "$n" = 0 ] && echo "PASS: no crash" || echo "FAIL: $n crashes"
echo done
