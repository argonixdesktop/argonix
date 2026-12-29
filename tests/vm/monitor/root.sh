# a service to stop and start and one that failed, for the Services page of System Monitor. Runs with run.py --systemd --file
u=/etc/systemd/system; touch $u/.w 2>/dev/null && rm $u/.w || u=/run/systemd/system; mkdir -p $u
printf '[Unit]\nDescription=Something to stop and start\n[Service]\nExecStart=/bin/sh -c "echo ready to serve; exec sleep 1000"\n[Install]\nWantedBy=multi-user.target\n' > $u/demo.service
printf '[Unit]\nDescription=Something that fails\n[Service]\nExecStart=/bin/false\n' > $u/broken.service
systemctl daemon-reload; systemctl start demo; systemctl start broken
# administrators may read the log, as on an installed system
setfacl -R -m g:wheel:rX /run/log/journal /var/log/journal 2>/dev/null
while sleep 1; do echo "$(cut -d. -f1 /proc/uptime) demo $(systemctl is-active demo) $(systemctl is-enabled demo 2>&1) terminal $(pgrep -xc Terminal) monitor $(m=$(pgrep -f 'MacOS/System Monitor' | head -1); sed 's/.*) //' /proc/${m:-none}/stat 2>/dev/null | awk '{print $12 + $13}' ) ticks"; done > /out/seen.txt
