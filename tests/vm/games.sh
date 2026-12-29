[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# explicit sync, tearing control, and Vulkan programs on Wayland and XWayland. Runs beside the session as root, see TESTING.md
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 5
p=$(pgrep -x Terminal); export $(tr '\0' '\n' < /proc/$p/environ | grep -E '^(WAYLAND_DISPLAY|XDG_RUNTIME_DIR|HOME|DISPLAY)=')
u() { setpriv --reuid=$(stat -c %u /proc/$p) --regid=$(stat -c %g /proc/$p) --groups "$(getent group video | cut -d: -f3)" env LD_LIBRARY_PATH= "$@"; }
shot() { rm -f /out/$1.png; touch /out/$1.want; for i in $(seq 60); do [ -e /out/$1.png ] && break; sleep .1; done; }
flips() { grep -c "flip $1" /out/logs/neuswc.log; }
u env HOLD=4 /out/syncobj > /out/syncobj.log 2>&1 &
while ! grep -q 'frames go on' /out/syncobj.log; do sleep .2; done; shot fullscreen; wait $!; cat /out/syncobj.log; sleep 1; shot after
echo "flips at the refresh: $(flips 'at the refresh$'), at once: $(flips 'at once'), refused: $(flips '.*refused')"
grep -a 'tear' /out/logs/neuswc.log | head -3
u vulkaninfo --summary 2>&1 | grep -E 'deviceName|driverName'
for wsi in wayland xcb; do
    u env WAYLAND_DEBUG=1 vkcube --wsi $wsi --c 600 > /out/vkcube-$wsi.log 2>&1 & c=$!
    sleep 4; shot vkcube-$wsi; wait $c; echo "vkcube $wsi: exit $?"
done
grep -ac 'syncobj_surface_v1.*set_acquire_point' /out/vkcube-wayland.log | sed 's/^/acquire points of vkcube on Wayland: /'
pgrep -l neuswc
echo done
