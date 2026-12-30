# pictures of several planes, see planes.c. run.sh OUTDIR
u=$(id -u tester)
while ! pgrep -u tester -x Dock > /dev/null; do sleep .2; done; sleep 3; before=$(pgrep -x neuswc)
setpriv --reuid $u --regid $u --init-groups env XDG_RUNTIME_DIR=/run/user/$u WAYLAND_DISPLAY=wayland-0 /out/planes
[ "$(pgrep -x neuswc)" = "$before" ] && echo "PASS: the compositor runs on" || echo "FAIL: the compositor ended"
echo done
