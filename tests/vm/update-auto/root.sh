# Updates that install themselves: the message that stays until it is answered, with /out/part message, and the switch in Settings, with page.
# Runs with run.py --systemd --file root.sh --file part, run.sh
P=$(cat /out/part); D=/var/lib/argonix/update; mkdir -p $D; now=$(date +%s); touch $D/auto; two='[{"repo":"extra","name":"mesa","version":"1:26.4-1","had":"1:26.3-1","size":31000000}]'
put() { echo "$1" > $D/state.new; chmod 644 $D/state.new; mv $D/state.new $D/state; }
if [ $P = message ]; then
    put "{\"checked\":$now,\"packages\":[],\"installed\":$now,\"after\":{\"need\":\"restart\",\"soon\":true,\"boot\":\"$(cat /proc/sys/kernel/random/boot_id)\",\"sessions\":[]}}"
    for i in $(seq 300); do a=$(pgrep -af 'bin/argonix-update-notify ') && break; sleep .25; done; [[ $a = *"Restart soon"*"Restart…"* ]] && echo "PASS: it reminds" || echo "FAIL: [$a]"
    sleep 1.5; touch /out/shown; sleep 12; pgrep -f 'bin/argonix-update-notify ' > /dev/null && echo "PASS: it stays" || echo "FAIL: it went"; touch /out/stays
    for i in $(seq 40); do pgrep -f 'bin/argonix-update-notify ' > /dev/null || { echo "PASS: its button is heard"; break; }; sleep .25; done; sleep 2; touch /out/asked
else
    put "{\"checked\":$now,\"packages\":$two,\"held\":\"battery\"}"
    until u=$(pgrep -xo Dock) && [ -n "$u" ]; do sleep .3; done; sleep 2
    e=$(tr '\0' '\n' < /proc/$u/environ | grep -E '^(WAYLAND_DISPLAY|XDG_|DBUS_|ARGON|HOME|PATH|LANG|FONTCONFIG|LD_)'); w=$(stat -c %u /proc/$u)
    setpriv --reuid $w --regid $(stat -c %g /proc/$u) --init-groups env -i $e /argon/Applications/Settings.app/Contents/MacOS/Settings update > /out/settings.txt 2>&1 &
    sleep 5; touch /out/page; sleep 3
    put "{\"checked\":$now,\"packages\":[],\"trouble\":\"hook\"}"; sleep 3; touch /out/hook; sleep 3
    sleep 22; pgrep -f 'bin/argonix-update-notify ' > /dev/null; pgrep -af 'bin/argonix-update-notify ' | grep -q "isn't finished" && echo "PASS: a failed last step is said" || echo "FAIL: nothing said"
fi
echo done
