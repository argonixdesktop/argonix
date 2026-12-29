# the RTL8723DE's drivers go out at the end of a restart. QEMU has no such chip, so the script looks for the VM's first PCI
# device instead, and btusb and the Wi-Fi driver are loaded without one. Runs with run.py --systemd, see run.sh
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 2
modprobe btusb; modprobe rtw88_8723de; lsmod | grep -E '^(btusb|rtw88_8723de) '
d=$(ls -d /sys/bus/pci/devices/* | head -1); id=$(cat $d/vendor):$(cat $d/device)
# into /usr itself, anything mounted below it is gone by then
n=/run/more; mkdir -p $n/lib/systemd/system-shutdown
s=$n/lib/systemd/system-shutdown
# <2>: the console shows only what is urgent this late
sed "s/0x10ec:0xd723/$id/; s/echo \"argonix:/echo \"<2>argonix:/" /out/argonix-8723de.shutdown > $s/chip; cp /out/argonix-8723de.shutdown $s/other
chmod 755 $s/*; mount -t overlay -o lowerdir=$n:/usr none /usr || echo "FAIL: /usr"
/usr/lib/systemd/system-shutdown/other reboot; [ $(lsmod | grep -cE '^(btusb|rtw88_8723de) ') = 2 ] && echo "PASS: without the chip nothing happens" || echo "FAIL: without the chip nothing happens"
echo done; sleep 1; systemctl reboot
