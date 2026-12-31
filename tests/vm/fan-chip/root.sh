# the search for a board's fan chip, with a modprobe that only pretends. Runs with run.sh
d=/run/t; mkdir -p $d/hw/hwmon0 $d/lib; echo k10temp > $d/hw/hwmon0/name; echo "ASUS" > $d/vendor; echo 3 > $d/kind; mkdir -p /var/lib/argonix; b=/argon/bin/argon-fans
cat > $d/modprobe <<'X'
#!/bin/bash
echo "$*" >> /run/t/log
[ "$1" = -q ] || exit 0
[ -e /run/t/none ] && exit 1
[ "$2" = it87 ] && { mkdir -p /run/t/hw/hwmon1; cd /run/t/hw/hwmon1; echo it8688 > name; echo 900 > fan1_input; echo 90 > pwm1; echo 2 > pwm1_enable; }; exit 0
X
chmod 755 $d/modprobe; mount --bind $d/lib /var/lib/argonix; mount --bind $d/hw /sys/class/hwmon; mount --bind $d/vendor /sys/class/dmi/id/sys_vendor; mount --bind $d/kind /sys/class/dmi/id/chassis_type; mount --bind $d/modprobe /usr/bin/modprobe
is() { eval "$2" && echo "PASS: $1" || { echo "FAIL: $1"; cat $d/log $d/lib/*; }; }
$b probe; is "the one that fits is found and kept" '[ "$(cat $d/lib/fan-chip)" = it87 ]'; is "the one before is unloaded, no other is tried" '[ "$(tr "\n" , < $d/log)" = "-q nct6775,-qr nct6775,-q it87," ]'; is "no mark is left" '[ ! -e $d/lib/fan-chip.trying ]'
rm -rf $d/hw/hwmon1 $d/log; $b probe; is "next time it is the first" '[ "$(cat $d/log)" = "-q it87" ]'
rm -rf $d/hw/hwmon1 $d/log; touch $d/none; $b probe; is "none fits" 'grep -q "^none " $d/lib/fan-chip'; rm $d/log; $b probe; is "not searched again with this kernel" '[ ! -e $d/log ]'
rm -f $d/lib/* $d/none; touch $d/lib/fan-chip.trying; $b probe; is "after a freeze it is left alone" '[ ! -e $d/log ]'
rm -f $d/lib/*; echo 10 > $d/kind; $b probe; is "not on a laptop" '[ ! -e $d/log ]'; rm -f $d/lib/*; echo 3 > $d/kind; echo "Apple Inc." > $d/vendor; $b probe; is "not on a Mac" '[ ! -e $d/log ]'; echo done
