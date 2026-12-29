# Software Update in Settings: what argonix-update writes down in each case, with made-up files. Runs with run.py --systemd --file, run.sh
mkdir -p /var/lib/argonix/update; s=/var/lib/argonix/update/state n=/run/argonix-update; now=$(date +%s)
two='[{"repo":"argon","name":"argonix","version":"26.5.r82-1","had":"26.5.r81-1","size":16100000},{"repo":"cachyos","name":"linux-cachyos","version":"7.4.1-1","had":"7.4.0-6","size":152000000},{"repo":"extra","name":"mesa","version":"1:26.4-1","had":"1:26.3-1","size":31000000}]'
put() { rm -f $n; echo "$1" > $s; [ -z "${2:-}" ] || echo "$2" > $n; chmod 644 $s $n 2>/dev/null; touch /out/at-$3; sleep 5; }
put "{\"checked\":$now,\"packages\":$two}" '' first
until u=$(pgrep -xo Dock) && [ -n "$u" ]; do sleep .3; done; sleep 2
e=$(tr '\0' '\n' < /proc/$u/environ | grep -E '^(WAYLAND_DISPLAY|XDG_|DBUS_|ARGON|HOME|PATH|LANG|FONTCONFIG|LD_)'); w=$(stat -c %u /proc/$u)
setpriv --reuid $w --regid $(stat -c %g /proc/$u) --init-groups env -i $e /argon/Applications/Settings.app/Contents/MacOS/Settings update > /out/settings.txt 2>&1 &
sleep 6; touch /out/ready; sleep 7
put "{\"checked\":$now,\"packages\":$two}" "{\"step\":\"load\",\"part\":0.62,\"time\":$now}" load
put "{\"checked\":$now,\"packages\":$two}" "{\"step\":\"install\",\"part\":0.4,\"time\":$now}" install
after() { echo "{\"checked\":$now,\"packages\":[],\"after\":{\"need\":\"$1\",\"boot\":\"$(cat /proc/sys/kernel/random/boot_id)\",\"sessions\":[\"$2\"]}}"; }
sid=$(tr '\0' '\n' < /proc/$u/environ | sed -n 's/^XDG_SESSION_ID=//p'); echo "session [$sid]" > /out/session
put "$(after logout "$sid")" '{"step":"done"}' logout; sleep 7
put "$(after restart "$sid")" '{"step":"done"}' restart; sleep 7
put "$(after logout another)" '{"step":"done"}' none
put "{\"checked\":$now,\"packages\":$two,\"trouble\":\"wait\"}" '{"step":"trouble"}' wait
touch /out/done; sleep 20
