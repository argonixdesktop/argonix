# made-up fans where the kernel's are, and the service
h=/run/hw; put() { mkdir -p "$(dirname "$1")"; echo "$2" > "$1"; }
mkdir -p /run/dev/pci/18.3 /run/dev/platform/nct6775.656 /run/dev/pci/0000:03:00.0
put $h/hwmon0/name k10temp; put $h/hwmon0/temp1_input 52000; ln -s /run/dev/pci/18.3 $h/hwmon0/device
put $h/hwmon1/name nct6798; ln -s /run/dev/platform/nct6775.656 $h/hwmon1/device
for i in 1 2 3 4; do put $h/hwmon1/fan${i}_input $((i * 410)); put $h/hwmon1/pwm$i 90; put $h/hwmon1/pwm${i}_enable 5; done; echo 0 > $h/hwmon1/fan3_input; echo 0 > $h/hwmon1/fan4_input
put $h/hwmon2/name amdgpu; ln -s /run/dev/pci/0000:03:00.0 $h/hwmon2/device; put $h/hwmon2/temp1_input 61000; put $h/hwmon2/fan1_input 1200; put $h/hwmon2/pwm1 80; put $h/hwmon2/pwm1_enable 2
chmod 755 /run/hw /run/hw/*; mount --bind $h /sys/class/hwmon || mount -t tmpfs none /sys/class/hwmon
sed 's|/usr/lib/argonix/bin|/argon/bin|' /out/argonix-fans.service > /etc/systemd/system/argonix-fans.service; sed 's|/usr/lib/argonix/bin/argon-fans|/argon/bin/argon-fans|' /out/org.argonix.policy > /usr/share/polkit-1/actions/org.argonix.policy; rm -f /etc/argonix/fans; systemctl daemon-reload; systemctl restart polkit
