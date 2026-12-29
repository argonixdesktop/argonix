# sleep with the lock before it. Runs as root beside the session with run.py --gl --systemd --file and the steps
# wait:30 wake: wait:12, results in /out/root.log
L=/run/user/1000/argon/locked
while ! pgrep -x LockScreen > /dev/null; do sleep .2; done; sleep 5
cat /sys/power/mem_sleep /sys/power/state
[ -e $L ] && echo "FAIL: locked already"
s=$(date +%s); systemctl suspend; echo "asked: $?"
for i in $(seq 100); do [ -e $L ] && break; sleep .1; done; [ -e $L ] && echo "PASS: locked"
sleep 6; journalctl -b --no-pager -o cat | grep -i 'suspend\|PM:\|sleep' | tail -15
for p in neuswc Dock MenuBar LockScreen; do pgrep -x $p > /dev/null && echo "PASS: $p runs" || echo "FAIL: $p is gone"; done
systemd-inhibit --list --no-legend | grep Argon; touch /out/awake.want; sleep 2; echo done
