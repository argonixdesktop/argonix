#!/bin/bash
# the time zone's helper with a computer on the internet. Run with --net --systemd
t=/argon/bin/argonix-timezone; r=/out/result; : > $r
for l in /sys/class/net/e*; do n=${l##*/}; ip link set "$n" up; ip addr add 10.0.2.15/24 dev "$n"; ip route add default via 10.0.2.2; done; echo nameserver 10.0.2.3 > /etc/resolv.conf; sleep 8
say() { echo "$1: $(readlink /etc/localtime) $(cat /etc/argonix/timezone 2> /dev/null) $(date +%Z)" >> $r; }
say before; $t update >> $r 2>&1; say update
$t set Europe/Paris >> $r 2>&1; say chosen
$t update >> $r 2>&1; say "update leaves a chosen one"
$t automatic on >> $r 2>&1; say automatic
$t set Nowhere/There >> $r 2>&1 && echo "WRONG: took a zone that is not there" >> $r
$t set ../../etc/passwd >> $r 2>&1 && echo "WRONG: left the folder" >> $r
echo done >> $r; touch /out/done
