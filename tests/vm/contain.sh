[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# in the VM beside the session: two programs crash the compositor in their requests. The first is closed and nothing else
# happens. The second comes too soon after, so the compositor starts again, and the Terminal is there with its shell
exec > /out/result 2>&1
while ! pgrep -x MenuBar > /dev/null || ! pgrep -x Terminal > /dev/null; do sleep .3; done; sleep 5
s=$(pgrep -x neuswc) d=$(pgrep -x Dock) t=$(pgrep -x Terminal) sh=$(pgrep -P $t | head -1); u=$(stat -c %u /proc/$d)
export $(tr '\0' '\n' < /proc/$t/environ | grep -E '^(HOME|XDG_|WAYLAND_|DBUS_)' | tr '\n' ' ')
as() { setpriv --reuid $u --regid $u --clear-groups "$@"; }
is() { [ "$2" = "$3" ] && echo "PASS: $1" || echo "FAIL: $1 ('$2', was '$3')"; }
as timeout 20 /out/shm mistake > /out/shm1.log 2>&1; sleep 2
is "the compositor goes on" "$(pgrep -x neuswc)" $s; is "the same Dock" "$(pgrep -x Dock)" $d; is "the same Terminal" "$(pgrep -x Terminal)" $t
is "the program that did it is gone" "$(pgrep -x shm)" ""
grep -a 'is closed for it' $XDG_RUNTIME_DIR/argon/neuswc.log
touch /out/contained; sleep 3
as timeout 20 /out/shm mistake > /out/shm2.log 2>&1; sleep 9
n=$(pgrep -x neuswc); [ -n "$n" ] && [ "$n" != $s ] && echo "PASS: the second starts another compositor" || echo "FAIL: compositor $n, was $s"
is "the same Terminal after that" "$(pgrep -x Terminal)" $t; is "with the same shell" "$(pgrep -P $t | head -1)" "$sh"
is "one Dock" "$(pgrep -xc Dock)" 1; is "the program that did it did not come back" "$(pgrep -x shm)" ""
echo done
