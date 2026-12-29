look() { ls -la --time-style=full-iso /var/lib/argonix-look; }
until pgrep -u tester -x Dock >/dev/null; do sleep .1; done; sleep 4; echo "after login:"; look
until [ -f /home/tester/.config/org.puredarwin.LockScreen.plist ]; do sleep .2; done; sleep 1; echo "after choosing:"; look
until [ -f /out/unlocked.png ]; do sleep .2; done
kill -TERM $(tr '\0' '\n' < /proc/$(pgrep -u tester -x Dock)/environ | sed -n 's/^ARGON_SESSION_PID=//p'); sleep 7
pgrep -x loginwindow >/dev/null && echo "PASS: back at login"; cat /tmp/login-logs/loginwindow.log | tail -5
# a file for tester that somebody else owns must be refused
mv /var/lib/argonix-look/1000 /var/lib/argonix-look/saved; cp /var/lib/argonix-look/saved /var/lib/argonix-look/1000; chown 1001 /var/lib/argonix-look/1000
until [ -f /out/login-after.png ]; do sleep .2; done
pkill -x loginwindow; sleep 4; echo restarted; touch /out/spoofed
