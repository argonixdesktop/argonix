# the windows of Files for sharing and printing, with the mouse: run.sh OUTDIR. Only programs of Argonix itself are there
h=/home/tester; mount -t tmpfs none /usr/share/applications; mkdir -p $h/Desktop/Films; echo "bread, milk" > $h/Desktop/list.txt; chown -R tester: $h
cp /out/argonix-sharing.service /etc/systemd/system/; systemctl daemon-reload
while ! pgrep -u tester -x bash > /dev/null; do sleep .2; done; sleep 4; pkill -u tester -x Terminal; sleep .5; touch /out/ready
for i in $(seq 200); do [ -e /etc/argonix/shares.json ] && grep -q Films /etc/argonix/shares.json && break; [ -e /out/end.png ] && break; sleep .3; done
grep -q '"name":"Films"' /etc/argonix/shares.json 2>/dev/null && echo "PASS: Files shares the folder" || echo "FAIL: nothing is shared"; touch /out/shared
while [ ! -e /out/end.png ]; do sleep .3; done; tail -5 /home/tester/.local/state/argon/*.log 2>/dev/null | grep -i sharing
echo done
