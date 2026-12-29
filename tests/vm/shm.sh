[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# in the VM beside the session: tests/vm/shm.c, and whether the compositor is still the same one afterwards
while ! pid=$(pgrep -x neuswc) || ! f=$(find /run /tmp -path '*argon/display' 2>/dev/null | head -1) || [ -z "$f" ]; do sleep .3; done; sleep 6
. "$f"; export WAYLAND_DISPLAY; dir=$(dirname "$(dirname "$f")"); u=$(stat -c %u "$f")
setpriv --reuid "$u" --regid "$u" --clear-groups env XDG_RUNTIME_DIR="$dir" WAYLAND_DISPLAY="$WAYLAND_DISPLAY" timeout 40 /out/shm > /out/shm.log 2>&1
[ "$(pgrep -x neuswc)" = "$pid" ] && echo "PASS: the compositor never ended" >> /out/shm.log || echo "FAIL: the compositor ended" >> /out/shm.log
grep -c DEBUG "$dir/argon/neuswc.log" | sed 's/^/debug lines: /' >> /out/shm.log; echo done
