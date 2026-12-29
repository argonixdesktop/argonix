# somebody is there again while the lock screen fades in: it must not lock. See TESTING.md for the steps
c=/home/tester/.config; f=$c/org.puredarwin.LockScreen.plist
while ! pgrep -x LockScreen > /dev/null; do sleep .2; done
mkdir -p $c; cat > $f <<P
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>IdleMinutes</key><integer>1</integer></dict></plist>
P
chown -R tester: $c; kill $(pgrep -x LockScreen); sleep 2; start=$(date +%s)


for i in $(seq 160); do [ -e /run/user/1000/argon/locked ] && { echo "FAIL: locked although somebody was there"; exit; }; [ -e /out/after.png ] && break; sleep .5; done; echo "PASS: stays open"
