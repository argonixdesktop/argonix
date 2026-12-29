[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# in the VM beside the session: the compositor ends the way a crash ends it, and each part of the desktop has to be there once
# afterwards. The session is held for a moment first, as it is while a core is written: that is when the parts come back early
exec > /out/result 2>&1
# pgrep takes 15 characters at most
n() { pgrep -c "^$1"; }
while ! pgrep -x MenuBar > /dev/null; do sleep .3; done; sleep 7
for round in 1 2; do
    old=$(pgrep -x neuswc); session=$(ps -o ppid= -p "$old" | tr -d ' ')
    kill -STOP "$session"; kill -SEGV "$old"; sleep 2.5; kill -CONT "$session"; sleep 9
    new=$(pgrep -x neuswc)
    [ -n "$new" ] && [ "$new" != "$old" ] && echo "PASS: round $round, another compositor" || echo "FAIL: round $round, compositor '$new'"
    for p in Dock MenuBar Finder pddecor NotificationCen LockScreen; do
        [ "$(n $p)" = 1 ] && echo "PASS: round $round, one $p" || echo "FAIL: round $round, $(n $p) times $p"
    done
done
echo done
