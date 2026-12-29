# Guest-only sample folders. Files opens the home directory.
while ! pgrep -x Terminal >/dev/null; do sleep .2; done
[ "$(hostname)" = argon-vm ] || exit 1
setpriv --reuid=1000 --regid=1000 --clear-groups bash -c '
cd /home/tester || exit
mkdir -p Downloads/{Archive,Photos} Projects/Argon "Reading List"
echo sample > Downloads/Notes.txt
echo sample > Projects/README.txt
'
sleep 4
echo done
while [ ! -s /out/pinned.png ]; do sleep .1; done
pkill -TERM -x Dock
while [ ! -s /out/removed.png ]; do sleep .1; done
if [ -f /home/tester/Projects/README.txt ]; then echo "original intact"; fi
