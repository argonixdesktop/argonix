# the next update while the last one waits for a log out: the page, the Argonix menu, and that a new Argonix is announced once although the wait was said. Runs with run.sh
D=/var/lib/argonix/update; mkdir -p $D /home/tester/.config; now=$(date +%s); f=/home/tester/.config/org.argonix.update.plist
put() { echo "$1" > $D/state.new; chmod 644 $D/state.new; mv $D/state.new $D/state; }
python3 -I -c "import plistlib,time; plistlib.dump({'Said':'logout','SaidAt':time.time(),'SaidVersion':'r131'},open('$f','wb'))"; chown -R tester: /home/tester/.config
until u=$(pgrep -u tester -xo Dock) && [ -n "$u" ]; do sleep .3; done; sleep 2
e=$(tr '\0' '\n' < /proc/$u/environ | grep -E '^(WAYLAND_DISPLAY|XDG_|DBUS_|ARGON|HOME|PATH|LANG|FONTCONFIG|LD_)'); sid=$(tr '\0' '\n' < /proc/$u/environ | sed -n 's/^XDG_SESSION_ID=//p')
after="\"after\":{\"need\":\"logout\",\"boot\":\"$(cat /proc/sys/kernel/random/boot_id)\",\"sessions\":[\"$sid\"]}"
put "{\"checked\":$now,\"packages\":[],$after}"
setpriv --reuid 1000 --regid 1000 --init-groups env -i $e /argon/Applications/Settings.app/Contents/MacOS/Settings update > /out/settings.txt 2>&1 &
sleep 5; touch /out/waits; sleep 2
put "{\"checked\":$now,$after,\"packages\":[{\"repo\":\"argon\",\"name\":\"argonix\",\"version\":\"26.5.r132.gabcdef0-1\",\"had\":\"26.5.r131.g78c63f9-1\",\"size\":16100000}]}"
sleep 3; touch /out/next
for i in $(seq 200); do a=$(pgrep -af 'bin/argonix-update-notify ') && break; sleep .25; done; [[ $a = *"Argonix r132 is available"* ]] && echo "PASS: the new Argonix is said" || echo "FAIL: [$a]"
python3 -I -c "import plistlib; d=plistlib.load(open('$f','rb')); print('PASS: once, and the wait keeps its day' if d['Said']=='logout' and d['SaidVersion']=='r132' else 'FAIL: %s' % d)"
echo done
