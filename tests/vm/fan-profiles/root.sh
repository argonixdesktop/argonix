# fan profiles from Control Center. Runs with run.sh
. /out/hardware.sh
mkdir -p /home/tester/.config; f=/home/tester/.config
python3 -I -c "
import plistlib
plistlib.dump({'ControlCenterModules': ['CCQuiet', 'CCDark', 'CCFans']}, open('$f/org.puredarwin.MenuBar.plist', 'wb'))
plistlib.dump({'OpenPane': 'fans'}, open('$f/org.puredarwin.Settings.plist', 'wb'))"
chown -R tester: $f; /argon/bin/argon-fans set nct6798@nct6775.656/1 manual 60; /argon/bin/argon-fans save Workshop; /argon/bin/argon-fans use auto
w=/sys/class/hwmon; is() { for i in $(seq 80); do eval "$2" && { echo "PASS: $1"; return; }; sleep .1; done; echo "FAIL: $1"; cat /etc/argonix/fans; echo done; exit; }
until pgrep -x Dock > /dev/null; do sleep .3; done; sleep 3; touch /out/ready
until [ -e /out/full.png ]; do sleep .1; done; is "Full Speed from Control Center" '[ "$(cat $w/hwmon1/pwm1)$(cat $w/hwmon1/pwm2)$(cat $w/hwmon2/pwm1)" = 255255255 ]'
until [ -e /out/own.png ]; do sleep .1; done; is "a saved one from Control Center" '[ "$(cat $w/hwmon1/pwm1)$(cat $w/hwmon1/pwm2_enable)" = 1535 ]'; touch /out/checked; echo done
