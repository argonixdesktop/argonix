# straight to the desktop after a start although there is a password, the login screen after a log out, and always when the account is gone. Runs with run.sh
until pgrep -x loginwindow > /dev/null; do sleep .1; done; until_() { for i in $(seq 150); do eval "$1" && return 0; sleep .1; done; return 1; }
check() { until_ "$2" && echo "PASS: $1" || echo "FAIL: $1"; }
b=/argon/bin/argonix-autologin; mkdir -p /usr/share/argon; cp /etc/greetd/config.toml /usr/share/argon/greetd.toml; cp /out/argonix-autologin.pam /etc/pam.d/argonix-autologin; c=/run/argonix-greetd.toml
$b on nobody 2> /dev/null && echo "FAIL: a system account is taken" || echo "PASS: a system account is refused"; $b on 'x"y' 2> /dev/null && echo "FAIL: a strange name" || echo "PASS: a strange name is refused"
again() { systemctl stop greetd; sleep .5; rm -f /run/greetd.run; systemctl start greetd; } # as after a start
PKEXEC_UID=1000 $b on; check 'on for who asked' '[ "$($b state)" = tester ]'; again
check 'straight to the desktop' 'pgrep -u tester -x Dock > /dev/null'; pgrep -x loginwindow > /dev/null && echo "FAIL: with the login screen" || echo "PASS: without the login screen"
s=$(loginctl list-sessions --no-legend | awk '$3=="tester" && $4=="seat0"{print $1}' | head -1); loginctl show-session "$s" -p Type -p Class -p Active -p Service | tr '\n' ' '; echo; check 'a desktop for logind' '[ "$(loginctl show-session "$s" -p Type --value)$(loginctl show-session "$s" -p Active --value)" = waylandyes ]'
sleep 3; touch /out/in; until_ '[ -e /out/desktop.png ]'
kill -TERM $(tr '\0' '\n' < /proc/$(pgrep -u tester -xo Dock)/environ | sed -n 's/^ARGON_SESSION_PID=//p'); check 'asks after a log out' 'pgrep -x loginwindow > /dev/null && ! pgrep -u tester -x Dock > /dev/null'
sleep 1; pgrep -x loginwindow > /dev/null && echo "PASS: and stays there" || echo "FAIL: it logged in again"
echo gone > /etc/argonix/autologin; again; check 'the login screen when the account is gone' 'pgrep -x loginwindow > /dev/null'; grep -q initial $c && echo "FAIL: still in the settings"
$b off; [ ! -e /etc/argonix/autologin ] && ! systemctl cat greetd | grep -q autologin && echo "PASS: off" || echo "FAIL: off"; again; check 'the login screen when it is off' 'pgrep -x loginwindow > /dev/null'; echo done
