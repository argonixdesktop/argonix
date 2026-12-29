# displays plugged in and out. Runs as root beside the session with run.py --gl --systemd --outputs 2 --file, results in
# /out/root.log, pictures beside it. Takes 40 s
plug() { echo "$2" > "$(echo /sys/class/drm/card*-Virtual-$1/status)"; udevadm trigger --subsystem-match=drm --action=change; sleep 2.5; }
shot() { rm -f /out/$1.png; touch /out/$1.want; for i in $(seq 40); do [ -e /out/$1.png ] && break; sleep .1; done; }
outputs() { python3 -c "import struct; print('  picture', *struct.unpack('>II', open('/out/$1.png','rb').read(24)[16:]))"; }
alive() { for p in neuswc Dock MenuBar Terminal LockScreen; do [ "$(pgrep -x $p)" = "${pid[$p]}" ] || { echo "FAIL: $p ended ($1)"; return; }; done; echo "PASS: all run on ($1)"; }
declare -A pid
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 5
for p in neuswc Dock MenuBar Terminal LockScreen; do pid[$p]=$(pgrep -x $p); done
shot start; outputs start; plug 2 off; alive "second display out"; shot one; outputs one
plug 2 on; alive "second display in"; shot two; outputs two
plug 1 off; alive "main display out"; shot othermain; outputs othermain
plug 1 on; alive "it is back"; shot back; outputs back
plug 1 off; plug 2 off; alive "none left"; plug 2 on; alive "one of them back"; shot last; outputs last
echo done
