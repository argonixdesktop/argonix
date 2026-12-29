# locks by itself after the set minute without input. Runs as root beside the session with run.py --systemd --file, results in
# /out/root.log. Takes 75 s, the steps must not touch anything
c=/home/tester/.config; f=$c/org.puredarwin.LockScreen.plist
while ! pgrep -x LockScreen > /dev/null; do sleep .2; done
mkdir -p $c; cat > $f <<P
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>IdleMinutes</key><integer>1</integer></dict></plist>
P
chown -R tester: $c; kill $(pgrep -x LockScreen); sleep 2; start=$(date +%s)
while [ ! -e /run/user/1000/argon/locked ]; do [ $(($(date +%s) - start)) -gt 70 ] && { echo "FAIL: not locked after 70 s"; exit; }; sleep .5; done
t=$(($(date +%s) - start)); [ $t -ge 45 ] && echo "PASS: locked after $t s idle" || echo "FAIL: locked after $t s already"
