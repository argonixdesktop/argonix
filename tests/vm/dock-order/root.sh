# Disposable guest only. Let argon-session restart the Dock after the drop.
while ! pgrep -x Terminal >/dev/null; do sleep .2; done
sleep 4
echo done
while [ ! -s /out/moved.png ]; do sleep .1; done
if [ "$(uname -n)" = argon-vm ]; then
    pkill -TERM -x Dock
fi
