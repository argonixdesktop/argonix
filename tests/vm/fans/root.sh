# the Fans page and the service behind it, with made-up fans where the kernel's are. Runs with run.sh
h=/run/hw; put() { mkdir -p "$(dirname "$1")"; echo "$2" > "$1"; }
mkdir -p /run/dev/pci/18.3 /run/dev/platform/nct6775.656 /run/dev/pci/0000:03:00.0
put $h/hwmon0/name k10temp; put $h/hwmon0/temp1_input 52000; ln -s /run/dev/pci/18.3 $h/hwmon0/device
put $h/hwmon1/name nct6798; ln -s /run/dev/platform/nct6775.656 $h/hwmon1/device
for i in 1 2 3 4; do put $h/hwmon1/fan${i}_input $((i * 410)); put $h/hwmon1/pwm$i 90; put $h/hwmon1/pwm${i}_enable 5; done; echo 0 > $h/hwmon1/fan3_input; echo 0 > $h/hwmon1/fan4_input
put $h/hwmon2/name amdgpu; ln -s /run/dev/pci/0000:03:00.0 $h/hwmon2/device; put $h/hwmon2/temp1_input 61000; put $h/hwmon2/fan1_input 1200; put $h/hwmon2/pwm1 80; put $h/hwmon2/pwm1_enable 2
chmod 755 /run/hw /run/hw/*; mount --bind $h /sys/class/hwmon || mount -t tmpfs none /sys/class/hwmon
sed 's|/usr/lib/argonix/bin|/argon/bin|' /out/argonix-fans.service > /etc/systemd/system/argonix-fans.service; sed 's|/usr/lib/argonix/bin/argon-fans|/argon/bin/argon-fans|' /out/org.argonix.policy > /usr/share/polkit-1/actions/org.argonix.policy; rm -f /etc/argonix/fans; systemctl daemon-reload; systemctl restart polkit
f=/home/tester/.config/org.puredarwin.Settings.plist; until pgrep -x Dock > /dev/null; do sleep .3; done; sleep 3; mkdir -p /home/tester/.config
python3 -I -c "import plistlib; plistlib.dump({'OpenPane': 'fans'}, open('$f', 'wb'))"; chown -R tester: /home/tester/.config; touch /out/ready
w=/sys/class/hwmon; [ -e $w/hwmon1/pwm1 ] || { echo "FAIL: no made-up fans"; echo done; exit; }
is() { for i in $(seq 100); do eval "$2" && { echo "PASS: $1"; return; }; sleep .1; done; echo "FAIL: $1"; cat /etc/argonix/fans; systemctl status argonix-fans --no-pager | tail -12; echo done; exit; }
until [ -e /out/manual.png ]; do sleep .1; done
is "Manual starts the service" 'systemctl -q is-active argonix-fans && [ "$(cat $w/hwmon1/pwm1_enable)" = 1 ]'; is "it is there after a restart too" 'systemctl -q is-enabled argonix-fans'
until [ -e /out/slid.png ]; do sleep .1; done; is "the slider sets the speed" '[ "$(cat $w/hwmon1/pwm1)" -gt 180 ]'; echo "pwm $(cat $w/hwmon1/pwm1)"
until [ -e /out/curve.png ]; do sleep .1; done; is "a curve" 'grep -q "^mode.*=curve" /etc/argonix/fans'; cat /etc/argonix/fans
kill -KILL $(systemctl show -p MainPID --value argonix-fans); is "it comes back after a crash" 'sleep .3; systemctl -q is-active argonix-fans && [ "$(cat $w/hwmon1/pwm1_enable)" = 1 ]'
for x in $(grep -o '^mode[^=]*' /etc/argonix/fans | cut -d. -f2-); do /argon/bin/argon-fans set "$x" auto; done; is "all automatic: the service is gone" '! systemctl -q is-active argonix-fans && ! systemctl -q is-enabled argonix-fans 2> /dev/null && [ "$(cat $w/hwmon1/pwm1_enable)" = 5 ]'; echo done
