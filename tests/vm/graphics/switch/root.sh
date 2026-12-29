[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# the switch of a laptop with two GPUs, made up from a file, and the way back when nobody logs in
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: '$2', not '$3'"; fi; }
# somebody logs in while this waits
ready() { for i in $(seq 150); do pgrep -x neuswc > /dev/null && pgrep -x Dock > /dev/null && pgrep -x MenuBar > /dev/null && return; sleep .2; done; }
g=/argon/bin/argonix-graphics; t=/etc/argonix/graphics-trial
ready; sleep 4
p=$(pgrep -x MenuBar); export $(tr '\0' '\n' < /proc/$p/environ | grep '^XDG_RUNTIME_DIR='); u=$(stat -c %u /proc/$p)
gpu() { setpriv --reuid=$u --clear-groups env XDG_RUNTIME_DIR=$XDG_RUNTIME_DIR /argon/bin/argon-gpu; }
card() { basename "$(ls -d /sys/class/drm/$(basename "$1")/device/drm/card*)"; }

# the switch
ok "no switch, no choice" "$($g state)" none
mount -t tmpfs none /sys/devices/platform; m=/sys/devices/platform/asus-nb-wmi/gpu_mux_mode; mkdir ${m%/*}; echo 0 > $m
ok "all on the fast one" "$($g state)" fast
setpriv --reuid=$u --clear-groups $g automatic 2> /dev/null; ok "not without an administrator" "$(cat $m)" 0
$g automatic; ok "changed" "$($g state | xargs) $(cat $m)" "automatic restart trial 1"
$g fast; ok "and back before the restart, nothing is tried" "$($g state | xargs) $(cat $m)" "fast 0"
$g automatic; echo 0 > $m; ok "a switch that shows the change only later" "$($g state | xargs)" "automatic restart trial"; echo 1 > $m
chmod 755 $m; mv $m $m.x; mkdir $m; $g fast 2> /dev/null; ok "a refused change stays as it was" "$?" 1; rmdir $m; mv $m.x $m
$g keep; ok "kept only after the restart" "$([ -e $t ] && echo there)" there

# the restart, with a systemctl that only says what it was asked for
printf '#!/bin/sh\necho "$@" >> /tmp/asked\n' > /tmp/systemctl; chmod 755 /tmp/systemctl; printf '#!/bin/sh\n' > /tmp/nobody; chmod 755 /tmp/nobody
start() { rm -f /run/argonix-graphics /tmp/asked; timeout ${1:-7} unshare -m sh -c "mount --bind /tmp/systemctl /usr/bin/systemctl; ${2:-true}; exec $g boot"; }
no="mount --bind /tmp/nobody /usr/bin/loginctl"
start 7 "$no" > /dev/null; ok "the first start waits for somebody" "$(sed -n 's/^tried=//p' $t) $(cat $m)" "$(cat /proc/sys/kernel/random/boot_id) 1"
start 7 "$no" > /dev/null; ok "still the same start, nothing goes back" "$(cat $m) $(cat /tmp/asked 2> /dev/null)" "1 "
sed -i 's/^tried=.*/tried=another/' $t; start 7 "$no"; ok "the next start goes back and restarts once" "$(cat $m) $(cat /tmp/asked) $([ -e $t ] && echo trial)" "0 reboot "
start; ok "after it nothing happens" "$(cat $m) $(cat /tmp/asked 2> /dev/null) $($g state | xargs)" "0  fast returned"

loginctl list-sessions --no-legend; $g automatic; ok "a new try forgets the old one" "$($g state | xargs)" "automatic restart trial"
start; ok "somebody with a password logged in, it stays" "$(cat $m) $([ -e $t ] && echo trial)" "1 "
n=$(id -un $u); $g fast; $g automatic; rm -f /run/argonix-graphics; echo 0 > $m; $g automatic; old=$(getent shadow $n | cut -d: -f2); passwd -d $n > /dev/null
start; ok "somebody without a password is no proof" "$([ -e $t ] && echo trial)" trial
$g keep; ok "but can say so" "$([ -e $t ] && echo trial)" ""; usermod -p "$old" $n
echo 0 > $m; rm -f /run/argonix-graphics; touch /out/settings
echo done
