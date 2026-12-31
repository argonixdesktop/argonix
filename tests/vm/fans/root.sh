# the Fans page and the service behind it, with made-up fans where the kernel's are. Runs with run.sh
. /out/hardware.sh
f=/home/tester/.config/org.puredarwin.Settings.plist; until pgrep -x Dock > /dev/null; do sleep .3; done; sleep 3; mkdir -p /home/tester/.config
python3 -I -c "import plistlib; plistlib.dump({'OpenPane': 'fans'}, open('$f', 'wb'))"; chown -R tester: /home/tester/.config; touch /out/ready
w=/sys/class/hwmon; [ -e $w/hwmon1/pwm1 ] || { echo "FAIL: no made-up fans"; echo done; exit; }
is() { for i in $(seq 100); do eval "$2" && { echo "PASS: $1"; return; }; sleep .1; done; echo "FAIL: $1"; cat /etc/argonix/fans; systemctl status argonix-fans --no-pager | tail -12; echo done; exit; }
until [ -e /out/manual.png ]; do sleep .1; done
is "Manual starts the service" 'systemctl -q is-active argonix-fans && [ "$(cat $w/hwmon1/pwm1_enable)" = 1 ]'; is "it is there after a restart too" 'systemctl -q is-enabled argonix-fans'
until [ -e /out/slid.png ]; do sleep .1; done; is "the slider sets the speed" '[ "$(cat $w/hwmon1/pwm1)" -gt 180 ]'; echo "pwm $(cat $w/hwmon1/pwm1)"
until [ -e /out/curve.png ]; do sleep .1; done; is "a curve" 'grep -q "^mode.*=curve" /etc/argonix/fans'; cat /etc/argonix/fans
is "saved as a profile" 'grep -q "^title=Loud$" /etc/argonix/fan-profiles/1 && grep -q "^preset=1$" /etc/argonix/fans'; is "and shown in Control Center" 'grep -aq CCFans /home/tester/.config/org.puredarwin.MenuBar.plist'
kill -KILL $(systemctl show -p MainPID --value argonix-fans); is "it comes back after a crash" 'sleep .3; systemctl -q is-active argonix-fans && [ "$(cat $w/hwmon1/pwm1_enable)" = 1 ]'
for x in $(grep -o '^mode[^=]*' /etc/argonix/fans | cut -d. -f2-); do /argon/bin/argon-fans set "$x" auto; done; is "all automatic: the service is gone" '! systemctl -q is-active argonix-fans && ! systemctl -q is-enabled argonix-fans 2> /dev/null && [ "$(cat $w/hwmon1/pwm1_enable)" = 5 ]'; echo done
