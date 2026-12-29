[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# root.sh for the VM: two simulated radios, one an access point of NetworkManager's, the other joins it
python3 - <<'P'
import ctypes
import os
c = ctypes.CDLL(None)
os.makedirs('/var/lib', exist_ok=True)
# nothing of the host's own network settings is read
for d in (b'/etc/NetworkManager', b'/var/lib', b'/root'): assert c.mount(b'tmpfs', d, b'tmpfs', 0, None) == 0, d
P
# plugins whose owner is not root are refused, and the shared tree's owner is nobody: NetworkManager gets root's own copies
for d in /usr/lib/NetworkManager/*-*/; do
    cp -r --no-preserve=ownership "$d" /tmp/nm-plugins
    python3 -c "import ctypes,sys; sys.exit(ctypes.CDLL(None).mount(b'/tmp/nm-plugins', sys.argv[1].encode(), None, 4096, None))" "$d"
done
mkdir -p /run/dbus /run/NetworkManager /etc/NetworkManager/{conf.d,system-connections} /var/lib/{NetworkManager,dbus}
printf '[main]\nplugins=keyfile\nauth-polkit=false\ndns=none\n' > /etc/NetworkManager/NetworkManager.conf
modprobe mac80211_hwsim radios=2; dbus-daemon --system --fork --nopidfile; sleep .5
wpa_supplicant -u & NetworkManager -d --log-level=INFO > /out/nm.log 2>&1 & 
for i in $(seq 20); do nmcli -t general status > /dev/null 2>&1 && break; sleep .5; done
# NetworkManager leaves simulated radios alone unless told
nmcli device set wlan0 managed yes; nmcli device set wlan1 managed yes; sleep 2
nmcli device status
nmcli connection add type wifi ifname wlan0 con-name ap ssid ArgonTest mode ap 802-11-wireless.band bg wifi-sec.key-mgmt wpa-psk wifi-sec.psk correct-horse ipv4.method manual ipv4.addresses 10.9.0.1/24 ipv6.method disabled
nmcli connection up ap
# NetworkManager's own DHCP server for shared connections does not start in the VM
dnsmasq --conf-file=/dev/null --user=root --group=root --port=0 --interface=wlan0 --dhcp-range=10.9.0.10,10.9.0.50 --leasefile-ro --pid-file=
# whatever every user could read while the join runs
( while sleep .02; do cat /proc/[0-9]*/cmdline 2>/dev/null | tr '\0' ' ' | grep -aoE 'nmcli[^/]*' ; done ) > /out/cmdlines &
# one join per run, a refused password takes NetworkManager most of a minute
if [ -e /out/wrong ]; then p=wrong-password; else p=correct-horse; fi
/out/wifi ArgonTest $p; echo "$p, exit $?"
nmcli -t -f GENERAL.STATE,IP4.ADDRESS device show wlan1
echo "saved: $(nmcli -t -f NAME connection show | grep -c '^ArgonTest')"
