while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 3
p=$(pgrep -n -x Terminal); export $(tr '\0' '\n' < /proc/$p/environ | grep -E "^(WAYLAND_DISPLAY|XDG_[A-Z_]*|HOME)=")
old=$(pgrep -x neuswc)
for how in immed create leave; do setpriv --reuid=$(stat -c %u /proc/$p) --regid=$(stat -c %g /proc/$p) --clear-groups env LD_LIBRARY_PATH= timeout 10 /out/client $how || echo "FAIL: $how ended with $?"; sleep .5; done
sleep 1; [ "$(pgrep -x neuswc)" = "$old" ] && echo "PASS: the desktop goes on" || echo "FAIL: the compositor crashed"
echo done
