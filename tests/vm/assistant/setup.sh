. /out/lib.sh
i=$(ls /sys/class/net | grep -v lo | head -1); ip link set lo up; ip link set $i up; ip addr add 10.0.2.15/24 dev $i 2> /dev/null; ip route add default via 10.0.2.2 2> /dev/null
echo nameserver 10.0.2.3 > /tmp/resolv; mount --bind /tmp/resolv "$(readlink -f /etc/resolv.conf)" || cp /tmp/resolv /etc/resolv.conf
until_ '[ -S /run/user/1000/argonix-assistant.sock ]' 100; sleep 1.5; touch /out/shown
# with STEPS something else is looked at, with the network
if [ -e /out/steps ]; then exec sleep 100; fi
until_ 'call config | grep -q "localhost:8099"' 100; check "the address was taken" 'call config | grep -q "localhost:8099"'
until_ '[ -s /tmp/asked ]' 60; check "one small question was asked" '[ "$(wc -l < /tmp/asked)" = 1 ]' 'cat /tmp/asked'
check "off until it was tried" 'call config | grep -Eq "\"on\": ?false"'
until_ 'call config | grep -Eq "\"on\": ?true"' 60; check "then it is on" 'call config | grep -Eq "\"on\": ?true"'
touch /out/on; until_ '[ -e /out/end ]' 60; echo done
