# Text Editor with a file of one line
u=$(id -u tester); until pgrep -u tester -x Dock > /dev/null; do sleep .2; done; sleep 2; pkill -x Terminal
e=$(tr '\0' '\n' < /proc/$(pgrep -xo Dock)/environ | grep -E '^(WAYLAND_DISPLAY|XDG_|DBUS_|ARGON|HOME|PATH|LANG)')
printf 'abcdef\n' > /home/tester/a.txt; chown tester: /home/tester/a.txt
x=$(find "/argon/Applications/Text Editor.app" -type f -perm -1 | head -1)
setpriv --reuid "$u" --regid "$u" --init-groups env -i $e "$x" /home/tester/a.txt > /out/editor.log 2>&1 &
sleep 4; touch /out/up; for n in 1 2; do until [ -e /out/look$n ]; do sleep .1; done; cp /home/tester/a.txt /out/$n.txt; touch /out/looked$n; done; echo done
