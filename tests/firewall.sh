#!/bin/bash
# What argonix-firewall lets through, between two private networks: nothing of this computer's own is touched. No root needed
set -u
if [ -z "${1:-}" ]; then
    d=$(mktemp -d); sed "s#/etc/argonix#$d/etc#g" "$(dirname "$0")/../build/src/linux/firewall/argonix-firewall" > "$d/fw"
    exec timeout 100 unshare -r -n bash "$0" "$d/fw"
fi
fw=$1; bad=0
unshare -n sleep 95 & p=$!; sleep .5
ip link add va0 type veth peer name vb0; ip link set vb0 netns $p; ip addr add 192.168.7.1/24 dev va0; ip link set va0 up; ip link set lo up
o() { nsenter -t $p -n "$@"; }
o ip addr add 192.168.7.2/24 dev vb0; o ip link set vb0 up; o ip link set lo up; sleep 2
python3 -m http.server 8000 --bind 0.0.0.0 > /dev/null 2>&1 & a=$!
o python3 -m http.server 8001 --bind 0.0.0.0 > /dev/null 2>&1 & b=$!
sleep 1
get() { curl -s -m1 -o /dev/null -w '%{http_code}' "$1" || true; }; ping1() { ping -c1 -W1 "$1" > /dev/null && echo yes || echo no; }
export -f get ping1
check() {
    local r; r="$(o bash -c 'get 192.168.7.1:8000') $(get 192.168.7.2:8001) $(get 192.168.7.1:8000) $(o bash -c 'ping1 192.168.7.1')"
    if [ "$r" = "$2 200 200 yes" ]; then echo "PASS $1"; else echo "FAIL $1: from outside, to outside, to itself, ping: $r"; bad=1; fi
}
check "without rules everything goes" 200
bash "$fw" on; check "on: nobody comes in, going out works" 000
bash "$fw" lan on; check "the local network may" 200
bash "$fw" lan off; check "and may not any more" 000
bash "$fw" off; check "off" 200
bash "$fw" on; nft add table inet other; bash "$fw" off; nft list tables | grep -q 'inet other' && echo "PASS rules of others stay" || { echo "FAIL rules of others stay"; bad=1; }
# remote login: from the local network and over Tailscale, from nowhere else, whether the firewall is on or not
python3 -m http.server 22 --bind :: > /dev/null 2>&1 & c=$!
way() { ip link add "$1" type veth peer name "$2"; ip link set "$2" netns $p; ip addr add "$3" dev "$1"; ip link set "$1" up; o ip addr add "$4" dev "$2"; o ip link set "$2" up; }
way va1 vb1 203.0.113.1/24 203.0.113.2/24; way tailscale0 vb2 100.64.7.1/24 100.64.7.2/24; way wg0 vb3 10.9.0.1/24 10.9.0.2/24; way virbr0 vb4 192.168.122.1/24 192.168.122.2/24
way va5 vb5 100.99.7.1/24 100.99.7.2/24
ip -6 addr add fd00:7::1/64 dev va0 nodad; o ip -6 addr add fd00:7::2/64 dev vb0 nodad; ip -6 addr add 2001:db8:7::1/64 dev va0 nodad; o ip -6 addr add 2001:db8:7::2/64 dev vb0 nodad; sleep 1.5
ssh() {
    local r="" at; for at in 192.168.7.1 '[fd00:7::1]' 100.64.7.1 203.0.113.1 '[2001:db8:7::1]' 100.99.7.1 10.9.0.1 192.168.122.1; do r+=" $(o bash -c "get 'http://$at:22'")"; done
    if [ "$r" = " $2" ]; then echo "PASS remote login $1"; else echo "FAIL remote login $1: near, near by IPv6, Tailscale, far, far by IPv6, Tailscale's addresses without it, another tunnel, a virtual machine: $r"; bad=1; fi
}
bash "$fw" on; bash "$fw" ssh on; ssh "on, firewall on" "200 200 200 000 000 000 000 000"; check "remote login opens nothing else" 000
bash "$fw" lan on; ssh "on, the local network let in" "200 200 200 000 000 000 000 000"; bash "$fw" lan off
bash "$fw" off; ssh "on, firewall off" "200 200 200 000 000 000 000 000"; check "firewall off with remote login" 200
bash "$fw" ssh off; nft list tables | grep -q 'inet argonix' && { echo "FAIL nothing stays when both are off"; bad=1; }
bash "$fw" on; [ "$(o bash -c 'get 192.168.7.1:22')" = 000 ] && echo "PASS remote login off: nobody near" || { echo "FAIL remote login off"; bad=1; }
[ "$(bash "$fw" state | xargs)" = "on off off" ] && echo "PASS what was chosen is kept" || { echo "FAIL state: $(bash "$fw" state | xargs)"; bad=1; }
kill $a $b $c $p; exit $bad
