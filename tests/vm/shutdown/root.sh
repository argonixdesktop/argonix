# a restart with everything of the session running: how long the session takes to end, and who is still there. A service that
# outlives the session writes it down. Runs with run.py --login, see run.sh
if [ -f /out/argonix-session-stop.conf ]; then
    r=/run/systemd; mkdir -p $r/system/session-.scope.d $r/system/user@.service.d $r/system.conf.d
    cp /out/argonix-session-stop.conf $r/system/session-.scope.d/; cp /out/argonix-user-stop.conf $r/system/user@.service.d/; cp /out/argonix-stop.conf $r/system.conf.d/
    systemctl daemon-reload
fi
until pgrep -u tester -x MenuBar > /dev/null; do sleep .2; done
as() { runuser -u tester -- env HOME=/home/tester XDG_RUNTIME_DIR=/run/user/1000 "$@"; }
c=/home/tester/.config/argonix/assistant; as mkdir -p $c /home/tester/.local/share/argonix/mail
python3 /out/ai.py > /dev/null 2>&1 &
echo '{}' | as tee $c/config.json > /dev/null; as touch /home/tester/.local/share/argonix/mail/mail.db
# the session starts both of them when the compositor comes back
pkill -SEGV -x neuswc; sleep 9
as $(ls -d /argon/bin/argonix-assistant) call set '{"address":"localhost:8099","service":"own","on":true}' > /dev/null 2>&1; sleep 4
cat > /run/watch.sh <<'W'
s=$(date +%s%N); while :; do
    n=$(( ($(date +%s%N) - s) / 100000000 )); cat /sys/fs/cgroup/user.slice/user-1000.slice/*.scope/cgroup.procs 2>/dev/null | while read -r p; do echo "$(cat /proc/$p/comm)"; done 2>/dev/null | sort | uniq -c | tr -s ' \n' ' ' | sed "s/^/$n: /" >> /out/left.txt; echo "$n" > /out/last; sleep .5; done
W
# one that will not end, in the session
for g in /sys/fs/cgroup/user.slice/user-1000.slice/session-*.scope; do bash -c 'trap "" TERM HUP; echo $$ > '$g'/cgroup.procs; exec -a stubborn tail -f /dev/null' & done
sleep .5; systemctl show "$(basename $(ls -d /sys/fs/cgroup/user.slice/user-1000.slice/session-*.scope | tail -1))" -p Id -p TimeoutStopUSec; systemctl show -p DefaultTimeoutStopUSec
pgrep -u tester -l > /out/before.txt; echo done; sleep 1; rm -f /out/left.txt
systemd-run -q -p DefaultDependencies=no -p IgnoreOnIsolate=yes --unit=watch bash /run/watch.sh; sleep 1.2; systemctl reboot
