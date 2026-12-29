# one person without a password: straight in after a start, not after a log out
until pgrep -x loginwindow >/dev/null; do sleep .05; done
for i in $(seq 100); do pgrep -u tester -x Dock >/dev/null && break; sleep .1; done
pgrep -u tester -x Dock >/dev/null && echo "PASS: straight in without a password" || echo "FAIL: straight in without a password"
# what the menu's Log Out does
kill -TERM $(tr '\0' '\n' < /proc/$(pgrep -u tester -x Dock)/environ | sed -n 's/^ARGON_SESSION_PID=//p'); sleep 7
pgrep -x loginwindow >/dev/null && ! pgrep -u tester -x Dock >/dev/null && echo "PASS: asks after a log out" || echo "FAIL: asks after a log out"
echo done
