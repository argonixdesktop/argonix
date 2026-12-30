# What's New comes by itself once after an update. run.sh OUTDIR
v=/argon/System/Library/CoreServices/SystemVersion.plist; h=/home/tester/.config
sed '/ProductUserVisibleVersion/s|26.5<|26.5 r139<|' $v > /tmp/v; mount --bind /tmp/v $v
mkdir -p $h/argonix; echo 138 > $h/argonix/whats-new; chown -R tester: $h
for i in $(seq 100); do pgrep -x WhatsNew > /dev/null && break; sleep .3; done
pgrep -x WhatsNew > /dev/null && echo "PASS: it came by itself" || echo "FAIL: it did not come"; sleep 2; touch /out/ready
[ "$(cat $h/argonix/whats-new)" = 139 ] && echo "PASS: and not a second time" || echo "FAIL: still $(cat $h/argonix/whats-new)"
while [ ! -e /out/gone.png ]; do sleep .3; done; pgrep -x WhatsNew > /dev/null && echo "FAIL: Escape did not close it" || echo "PASS: Escape closes it"
echo done
