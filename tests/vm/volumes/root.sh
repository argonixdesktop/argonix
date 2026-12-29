# drives: the computer's own and USB ones. Runs as root beside the session, see run.sh
M=/run/media/tester; ok() { if eval "$2"; then echo "PASS: $1"; else echo "FAIL: $1"; fi; }
until_() { for i in $(seq 200); do eval "$1" && return 0; sleep .2; done; return 1; }
at() { findmnt -nro TARGET "$1" 2> /dev/null; }
while ! pgrep -x Finder > /dev/null; do sleep .2; done
ok "an internal drive is there after the login" 'until_ "[ -e $M/Games/hello.txt ]"'
ok "so is one from Windows, without a name" 'until_ "lsblk -nro FSTYPE,MOUNTPOINTS | grep -q \"^ntfs /run/media\""'
ok "firmware's partition stays out" '! lsblk -nro LABEL,MOUNTPOINTS | grep -q "^ESP /"'
touch /out/1
ok "a USB drive is there once plugged in" 'until_ "[ -d \"$M/My Stick\" ] && findmnt \"$M/My Stick\" > /dev/null"'
ok "programs on it cannot become root" 'findmnt -no OPTIONS "$M/My Stick" | grep nosuid | grep -q nodev'
ok "its owner can write" 'su tester -c "echo x > \"$M/My Stick/new.txt\""'
ok "Ventoy's own partition stays out" '! lsblk -nro LABEL,MOUNTPOINTS | grep -q "^VTOYEFI /"'
lsblk -o NAME,FSTYPE,LABEL,MOUNTPOINTS; cat /out/logs/argonix-volumes.log
touch /out/2
ok "the eject button takes it off" 'until_ "! findmnt \"$M/My Stick\" > /dev/null"'
sleep 1; ok "it is not mounted again by itself" '! findmnt "$M/My Stick" > /dev/null'
touch /out/3; until_ '! [ -b /dev/sda1 ]'; touch /out/4
ok "plugged in again it is back" 'until_ "findmnt \"$M/My Stick\" > /dev/null"'
sleep 1; touch /out/5
ok "pulled out without ejecting, nothing is left of it" 'until_ "! grep -q Stick /proc/self/mountinfo && ! ls $M | grep -q Stick"'
s=$(loginctl --no-legend | awk '$3 == "tester" {print $1; exit}'); loginctl lock-session $s; sleep 3; touch /out/6
ok "plugged in while locked, it waits" 'until_ "[ -b /dev/sda1 ]"; sleep 3; [ -b /dev/sda1 ] && ! findmnt "$M/My Stick" > /dev/null'
loginctl unlock-session $s
ok "and is there after the unlock, under its own name" 'until_ "findmnt \"$M/My Stick\" > /dev/null"'
systemctl --failed --no-legend | grep volume; journalctl -b --no-pager -o cat | grep -i 'volume-gone\|cleaning up' | head -4
ok "the helper runs" 'pgrep -x argonix-volumes > /dev/null'
grep VmRSS /proc/$(pgrep -x argonix-volumes)/status; coredumpctl --no-pager 2>&1 | tail -2
echo done
