u=$(id -u tester); while ! pgrep -u tester -x Dock > /dev/null; do sleep .2; done; sleep 3
as() { setpriv --reuid "$u" --regid "$u" --init-groups env HOME=/tmp/home XDG_RUNTIME_DIR="/run/user/$u" WAYLAND_DISPLAY=wayland-0 "$@"; }
touch /out/ready; sleep 3
install -d -o "$u" /tmp/home; as timeout 40 /out/client
if [ -x /out/chrome/chrome ]; then
    echo '<textarea autofocus style="position:fixed;inset:0;width:100%;height:100%;background:#dde">text to paste over</textarea>' > /tmp/home/p.html
    as /out/chrome/chrome --no-sandbox --no-first-run --ozone-platform=wayland --start-maximized --user-data-dir=/tmp/home/c /tmp/home/p.html > /tmp/chrome.log 2>&1 &
    sleep 10
fi
touch /out/shown; sleep 6; echo done
