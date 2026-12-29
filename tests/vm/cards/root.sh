# a display on a second graphics card, which shows what the first one draws: there from the start, plugged out and in. Runs as
# root beside the session with run.py --systemd --gpus 2 --file, with --gl and without. Results in /out/root.log. Takes 30 s
check() { if eval "$2"; then echo "PASS: $1"; else echo "FAIL: $1"; fi; }
main=$(ls -l /proc/$(pgrep -x neuswc | head -1)/fd 2>/dev/null | grep -o 'dri/card[0-9]*' | head -1)
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 5
pid=$(pgrep -x neuswc)
open() { ls -l /proc/$pid/fd | grep -o 'dri/card[0-9]*' | sort -u | wc -l; }
shown() { sed -n 's/^.*allocated by = \(neuswc\).*/\1/p' /sys/kernel/debug/dri/$1/framebuffer | wc -l; }
second=$(for c in /sys/class/drm/card[0-9]; do n=${c##*card}; ls -d $c-Virtual-* | wc -l | grep -qx 1 && echo $n; done | tail -1)
plug() { echo "$1" > "$(echo /sys/class/drm/card$second-Virtual-*/status)"; udevadm trigger --subsystem-match=drm --action=change; sleep 3; }
mount -t debugfs none /sys/kernel/debug 2>/dev/null
echo "second card: $second"; ls -d /sys/class/drm/card*-*
check "both cards are open" '[ $(open) = 2 ]'
check "the second card shows the desktop" '[ $(shown $second) -ge 2 ]'
grep '^plane\|crtc=\|crtc-pos\|allocated by' /sys/kernel/debug/dri/$second/state | head -12
touch /out/both; sleep 3
plug off; check "display out: the desktop runs on" '[ "$(pgrep -x neuswc)" = "$pid" ]'
sleep 2; check "display out: the second card is let go" '[ $(open) = 1 ]'
plug on; check "display in: the desktop runs on" '[ "$(pgrep -x neuswc)" = "$pid" ]'
check "display in: the second card shows the desktop again" '[ $(open) = 2 ] && [ $(shown $second) -ge 2 ]'
touch /out/again; sleep 3
for i in 1 2 3 4; do plug off; plug on; done
check "four times more" '[ "$(pgrep -x neuswc)" = "$pid" ] && [ $(open) = 2 ]'
echo done
