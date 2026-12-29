# the screen lock: stays when the lock program or the compositor dies, on every display. Runs as root beside the session
# with run.py --gl --systemd --outputs 2 --file, results in /out/root.log. Takes 50 s
R=/run/user/1000/argon
session() { loginctl list-sessions --no-legend | awk '$3=="tester"{print $1; exit}'; }
hint() { loginctl show-session "$(session)" -p LockedHint --value; }
until_() { for i in $(seq 75); do eval "$1" && return 0; sleep .2; done; return 1; }
check() { until_ "$2" && echo "PASS: $1" || echo "FAIL: $1"; }
shot() { touch /out/$1.want; until_ "[ -e /out/$1.png ]"; }
until_ 'pgrep -x Dock && pgrep -x LockScreen' > /dev/null; sleep 4
check "logind waits for the lock before sleep" 'systemd-inhibit --list --no-legend | grep -q Argon'
loginctl lock-session "$(session)"
check "locks when logind asks" '[ -e $R/locked ] && [ "$(hint)" = yes ]'
sleep 1; shot two
old=$(pgrep -x LockScreen); kill -9 $old; sleep .5; shot dead
[ -e $R/locked ] && echo "PASS: still locked without the lock program" || echo "FAIL: open without the lock program"
check "a new lock program takes over" 'n=$(pgrep -x LockScreen) && [ "$n" != "$old" ]'
sleep 3; shot again
old=$(pgrep -x neuswc); kill -SEGV $old
check "the compositor is back after a crash" 'n=$(pgrep -x neuswc) && [ "$n" != "$old" ] && pgrep -x Dock > /dev/null && pgrep -x LockScreen > /dev/null'
[ -e $R/locked ] && echo "PASS: still locked after the crash" || echo "FAIL: open after the crash"
sleep 5; shot crash
old=$(pgrep -x LockScreen); loginctl unlock-session "$(session)"
check "opens when logind asks" '[ ! -e $R/locked ] && [ "$(hint)" = no ]'
sleep 1; shot open
[ "$(pgrep -x LockScreen)" = "$old" ] && echo "PASS: the lock program runs on" || echo "FAIL: the lock program ended"
echo done
