# Logs with real errors and with messages that are none. run.sh OUTDIR, errors.png shows the page of errors: only what backupd says belongs there
journalctl --rotate; journalctl --vacuum-time=1s > /dev/null 2>&1; mount -t tmpfs none /usr/share/applications
say() { systemd-cat -t "$1" -p "$2" echo "$3"; }
say greetd err "pam_unix(greetd:auth): conversation failed"; say dbus-broker-launch warning "Activation request for 'org.example' failed."
say backupd info "copying 1 file"; say backupd err "The disk is full, nothing was saved"; say backupd warning "3 files were left out"
printf '[Unit]\nDescription=Example that needs two tries\n[Service]\nType=oneshot\nExecStart=/bin/sh -c "[ -e /run/second ]"\n' > /etc/systemd/system/twice.service; systemctl daemon-reload; systemctl start twice; sleep 1; touch /run/second; systemctl start twice
systemctl stop argonix-timezone.timer argonix-timezone 2> /dev/null; mkdir -p /var/lib/lastlog; chmod -R a+rX /run/log/journal /var/log/journal 2> /dev/null
while ! pgrep -u tester -x bash > /dev/null; do sleep .2; done; sleep 4; pkill -u tester -x Terminal; sleep .5; touch /out/ready
while [ ! -e /out/errors.png ]; do sleep .3; done; echo done
