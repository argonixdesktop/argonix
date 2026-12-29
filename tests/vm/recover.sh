[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# the compositor crashes, then hangs, under a running session. Runs beside it, results in /out/result
exec >> /out/result 2>&1
ready() { for i in $(seq 100); do [ -f $XDG_RUNTIME_DIR/argon/display ] && pgrep -x neuswc > /dev/null && pgrep -x Dock > /dev/null && pgrep -x MenuBar > /dev/null && return; sleep .2; done; }
shot() { touch /out/$1.want; for i in $(seq 100); do [ -e /out/$1.png ] && break; sleep .1; done; }
ready; sleep 3; old=$(pgrep -x neuswc); kill -SEGV $old; sleep 1.5; ready; sleep 5; new=$(pgrep -x neuswc)
[ -n "$new" ] && [ "$new" != "$old" ] && pgrep -x Dock > /dev/null && pgrep -x MenuBar > /dev/null && echo "PASS: back after a crash" || echo "FAIL: not back after a crash"
shot crash; kill -STOP $new; sleep 32; ready; sleep 5; last=$(pgrep -x neuswc)
[ -n "$last" ] && [ "$last" != "$new" ] && pgrep -x Dock > /dev/null && echo "PASS: back after a hang" || echo "FAIL: not back after a hang"
shot hang; echo done
