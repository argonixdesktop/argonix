#!/bin/bash
# run.sh [argon-fans]: the fan service with made-up hardware, as nobody special and far from the real fans. Some seconds
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../.." && pwd); w=$(mktemp -d); trap 'kill $p 2> /dev/null; rm -rf "$w"' EXIT; p=; bad=0
b=$w/argon-fans; [ -n "${1:-}" ] && b=$1 || cc -std=gnu17 -g -fsanitize=address,undefined -o "$b" "$top"/linux/fans/{argon-fans,fans}.c || exit 1
cc -w -shared -fPIC -o "$w/nvml.so" "$t/nvml.c" || exit 1
export ARGON_FANS_SYS=$w/sys ARGON_FANS_KEPT=$w/kept ARGON_FANS_RUN=$w/run ARGON_FANS_TURNED=$w/turned ARGON_FANS_PRESETS=$w/presets ARGON_FANS_NVML=$w/nvml.so ARGON_FANS_CARD=$w ARGON_FANS_STEP=60 ASAN_OPTIONS=detect_leaks=0
h=$w/sys/class/hwmon; put() { mkdir -p "$(dirname "$1")"; echo "$2" > "$1"; }
dev() { mkdir -p "$w/sys/devices/$2" "$h/$1"; ln -s "$w/sys/devices/$2" "$h/$1/device"; }
put $w/sys/module/nvidia/version 1; put $w/sys/class/dmi/id/chassis_type 3; echo 40 > $w/heat0; echo -1 > $w/fan0; echo -1 > $w/fan1
dev hwmon0 pci/18.3; put $h/hwmon0/name k10temp; put $h/hwmon0/temp1_input 40000
dev hwmon1 platform/nct6775.656; put $h/hwmon1/name nct6798
for i in 1 2 3; do put $h/hwmon1/fan${i}_input $((i * 500)); put $h/hwmon1/pwm$i 90; put $h/hwmon1/pwm${i}_enable 5; done; echo 0 > $h/hwmon1/fan3_input
dev hwmon2 pci/03.0; put $h/hwmon2/name amdgpu; put $h/hwmon2/temp1_input 50000; put $h/hwmon2/fan1_input 0; put $h/hwmon2/pwm1 0; put $h/hwmon2/pwm1_enable 2
dev hwmon3 platform/applesmc.768; put $h/hwmon3/name applesmc; put $h/hwmon3/fan1_label HDD; for x in input:1000 min:1000 max:5000 output:1000 manual:0; do put $h/hwmon3/fan1_${x%:*} ${x#*:}; done
dev hwmon4 platform/locked; put $h/hwmon4/name locked; put $h/hwmon4/fan1_input 700; put $h/hwmon4/pwm1 90; put $h/hwmon4/pwm1_enable 2; chmod 444 $h/hwmon4/pwm1
is() { local i; for i in $(seq 40); do eval "$2" && { echo "PASS: $1"; return; }; sleep .05; done; echo "FAIL: $1"; "$b" status; bad=1; }
v() { cat "$h/$1"; }; B=nct6798@nct6775.656 N=nvidia@GPU-1234 A=amdgpu@03.0 M=applesmc@applesmc.768; C=30:50,40:100,50:150,60:200,70:210,80:220,90:240,100:255
go() { "$b" run 2>> $w/log & p=$!; }; hup() { kill -HUP $p; }
"$b" status > $w/status; for x in "Fan 1: 500 rpm" "Graphics fan" "HDD fan" "RTX 9999 fan 2" "locked@locked/1"; do grep -q "$x" $w/status && echo "PASS: there is $x" || { echo "FAIL: no $x"; bad=1; }; done
grep 'locked@' $w/status | grep -q 'cannot be set' && echo "PASS: a locked one cannot be set" || { echo "FAIL: locked"; bad=1; }
"$b" set $B/1 manual 40; "$b" set $B/2 curve processor $C; "$b" set $N/0 manual 10; "$b" set $N/1 curve $N $C; "$b" set $M/1 manual 50; "$b" name $B/1 "$(printf 'Front\nfan')"
"$b" set $B/1 manual 101 2> /dev/null; is "too much is refused" "[ $? = 2 ]"; "$b" set $B/2 curve nowhere $C 2> /dev/null; is "an unknown heat is refused" "[ $? = 2 ]"; "$b" set ../../x manual 5 2> /dev/null; is "an unknown fan is refused" "[ $? = 1 ]"
go
is "by hand" '[ $(v hwmon1/pwm1) = 102 ] && [ $(v hwmon1/pwm1_enable) = 1 ]'; is "by its curve" '[ $(v hwmon1/pwm2) = 100 ]'; is "the third is left alone" '[ $(v hwmon1/pwm3)$(v hwmon1/pwm3_enable) = 905 ]'
is "NVIDIA not below its least" '[ $(cat $w/fan0) = 30 ]'; is "NVIDIA by its curve" '[ $(cat $w/fan1) = 39 ]'; is "a Mac's by its speed" '[ $(v hwmon3/fan1_manual) = 1 ] && [ $(v hwmon3/fan1_output) = 3007 ]'; is "it has its name" '"$b" status | grep -q "^Frontfan: "'
echo 55000 > $h/hwmon0/temp1_input; is "warmer is faster" '[ $(v hwmon1/pwm2) -ge 173 ]'; echo 96000 > $h/hwmon0/temp1_input; is "too hot: by hand is not slow any more" '[ $(v hwmon1/pwm1) = 204 ]'
echo 40000 > $h/hwmon0/temp1_input; is "and slow again" '[ $(v hwmon1/pwm1) = 102 ] && [ $(v hwmon1/pwm2) -le 104 ]'; echo 90 > $w/heat0; is "a hot card is cooled" '[ $(cat $w/fan0) = 50 ]'; echo 40 > $w/heat0
echo 5 > $h/hwmon1/pwm1_enable; echo 7 > $h/hwmon1/pwm1; is "taken again after sleep" '[ $(v hwmon1/pwm1_enable) = 1 ] && [ $(v hwmon1/pwm1) = 102 ]'
"$b" set $B/1 auto; hup; is "automatic is as before" '[ $(v hwmon1/pwm1_enable) = 5 ]'; is "the others go on" '[ $(v hwmon1/pwm2_enable) = 1 ]'
mv $h/hwmon0/temp1_input $w/gone; is "without a heat it is automatic" '[ $(v hwmon1/pwm2_enable) = 5 ]'; mv $w/gone $h/hwmon0/temp1_input; is "and goes on with one" '[ $(v hwmon1/pwm2_enable) = 1 ]'
chmod 444 $h/hwmon1/pwm2; echo 47000 > $h/hwmon0/temp1_input; is "one that says no is automatic" '[ $(v hwmon1/pwm2_enable) = 5 ]'; chmod 644 $h/hwmon1/pwm2; is "and is tried again" '[ $(v hwmon1/pwm2_enable) = 1 ] && [ $(v hwmon1/pwm2) -gt 110 ]'
kill -TERM $p; wait $p; is "at its end all are given back" '[ $(v hwmon1/pwm2_enable)$(v hwmon3/fan1_manual)$(cat $w/fan0)$(cat $w/fan1) = 50-1-1 ] && [ -z "$(ls $w/run)" ]'
go; is "it starts again" '[ $(v hwmon1/pwm2_enable) = 1 ]'; kill -KILL $p; wait $p 2> /dev/null; "$b" release; is "a crash gives them back too" '[ $(v hwmon1/pwm2_enable)$(cat $w/fan1) = 5-1 ]'
echo 2 > $h/hwmon2/pwm1_enable; "$b" set $A/1 curve hottest $C; go; is "an AMD card by the hottest" '[ $(v hwmon2/pwm1) = 150 ]'; chmod 444 $h/hwmon2/pwm1_enable; kill -TERM $p; wait $p; is "one that cannot be given back turns fast" '[ $(v hwmon2/pwm1) = 255 ]'
# what is there
export XDG_RUNTIME_DIR=$w/login; mkdir -p $w/login; chmod 644 $h/hwmon2/*; rm -f $w/kept; no() { "$b" status | grep -q "^no fan on $1:"; }
for i in 1 2 3; do echo 255 > $h/hwmon1/pwm$i; done; is "nothing on the third" 'no "Fan 3" && ! no "Fan 1" && ! no "Graphics fan"'
"$b" set $B/3 manual 100; is "nor at full speed" 'no "Fan 3"'; echo 0 > $h/hwmon1/fan1_input; is "one that turned stays when it rests" '! no "Fan 1"'
echo 0 > $w/rpm0; echo 0 > $w/rpm1; is "a cool card rests" '! no "RTX 9999 fan 1" && ! no "RTX 9999 fan 2"'; echo 900 > $w/rpm0; is "its second one is none" 'no "RTX 9999 fan 2" && ! no "RTX 9999 fan 1"'; echo 0 > $w/rpm0; is "and is none when it rests" 'no "RTX 9999 fan 2"'
rm $w/login/* $w/turned/*; is "not after the next login" 'no "Fan 1"'; "$b" set $B/1 manual 10; echo 25 > $h/hwmon1/pwm1; is "one slowed until it stood stays" '! no "Fan 1"'; "$b" set $B/3 manual 0; go; is "one that stands is tried at full speed" '[ $(v hwmon1/pwm3) = 255 ]'; echo 800 > $h/hwmon1/fan1_input; is "then it is as it was set" '[ $(v hwmon1/pwm3) = 0 ] && [ $(v hwmon1/pwm1) = 26 ]'
echo 0 > $h/hwmon1/fan1_input; is "nothing was there" 'no "Fan 3"'; is "something was there" '! no "Fan 1"'; hup; sleep .2; is "and it is not tried again" '[ $(v hwmon1/pwm3) = 0 ]'; kill -TERM $p; wait $p
# profiles
rm -f $w/kept; now() { "$b" status | grep -q "^in use: $1 "; }; for i in 1 2 3; do echo 5 > $h/hwmon1/pwm${i}_enable; done; echo 1 > $w/rpm0
is "nothing set is Automatic" 'now Automatic'; "$b" set $B/1 manual 60; is "something set is one's own" 'now "My Settings"'; "$b" use full; go
is "full speed" '[ $(v hwmon1/pwm1)$(v hwmon1/pwm2)$(cat $w/fan0) = 255255100 ] && now "Full Speed"'; "$b" use mine; hup; is "back to what was set" '[ $(v hwmon1/pwm1) = 153 ] && [ $(v hwmon1/pwm2_enable) = 5 ] && [ $(cat $w/fan0) = -1 ] && now "My Settings"'
"$b" save "$(printf 'Work\nshop')"; "$b" set $B/2 manual 80; "$b" use quiet; hup; is "quiet" '[ $(v hwmon1/pwm1) = 77 ] && [ $(cat $w/fan0) = -1 ] && now Quiet'
"$b" use 1; hup; is "a saved one, with what was changed later" '[ $(v hwmon1/pwm1) = 153 ] && [ $(v hwmon1/pwm2) = 204 ] && now Workshop'; "$b" use full; "$b" set $B/1 manual 50; is "ours stay what they are" 'now "My Settings"'
"$b" use 1; "$b" save Workshop; is "the same name is the same one" '[ $(ls $w/presets | grep -c "^[0-9]") = 1 ]'; for x in ../kept 1/../1 9 "" 0; do "$b" use "$x" 2> /dev/null && { echo "FAIL: use $x"; bad=1; }; "$b" forget "$x" 2> /dev/null && { echo "FAIL: forget $x"; bad=1; }; done
"$b" forget 1; is "forgotten, the fans stay" 'now "My Settings" && ! "$b" status | grep -q Workshop && [ $(v hwmon1/pwm2) = 204 ]'; for i in $(seq 12); do "$b" save "P$i"; done; "$b" save P13 2> /dev/null; is "not more than twelve" '[ $? = 5 ] || ! "$b" status | grep -q P13'
"$b" set $B/1 manual 20 & "$b" set $B/2 manual 30 & "$b" set $B/3 manual 40 & wait %2 %3 %4 2> /dev/null; is "three at once, none is lost" '[ $(grep -c "^manual.*=[234]0$" $w/kept) = 3 ]'
"$b" use auto; hup; is "all automatic" '[ $(v hwmon1/pwm1_enable)$(v hwmon1/pwm2_enable) = 55 ] && ! grep -q ^mode $w/kept && now Automatic'; kill -TERM $p; wait $p
# a laptop whose firmware takes curves
rm -rf $w/sys $w/kept; put $w/sys/class/dmi/id/chassis_type 10; mkdir -p $w/sys/firmware/acpi; echo "quiet balanced performance" > $w/sys/firmware/acpi/platform_profile_choices; echo balanced > $w/sys/firmware/acpi/platform_profile
dev hwmon0 platform/asus-nb-wmi; put $h/hwmon0/name asus; put $h/hwmon0/fan1_input 2100; put $h/hwmon0/fan1_label cpu_fan; put $h/hwmon0/pwm1_enable 2
dev hwmon1 platform/asus-nb-wmi2; put $h/hwmon1/name asus_custom_fan_curve; put $h/hwmon1/pwm1_enable 2; for i in 1 2 3 4 5 6 7 8; do put $h/hwmon1/pwm1_auto_point${i}_temp $((20 + i * 10)); put $h/hwmon1/pwm1_auto_point${i}_pwm $((i * 20)); done
id=$("$b" status | sed -n 's/^.*curve in the firmware.*\[\(.*\)\]$/\1/p' | head -1); is "a laptop's fan takes a curve" '[ -n "$id" ]'
"$b" set "$id" manual 0; is "a laptop by hand" '[ $(v hwmon1/pwm1_enable)$(v hwmon1/pwm1_auto_point1_pwm) = 10 ] && [ $(v hwmon1/pwm1_auto_point8_pwm) -ge 204 ]'; is "and it says so" '"$b" status | grep -q "by hand 0%"'
"$b" set "$id" curve processor $C; is "a laptop's curve" '[ $(v hwmon1/pwm1_auto_point3_pwm) = 150 ] && "$b" status | grep -q "curve 30:50"'; "$b" profile quiet; is "another mode, without its curve" '[ "$(cat $w/sys/firmware/acpi/platform_profile)" = quiet ]'
"$b" profile balanced; "$b" use full; is "a laptop at full speed, in this mode" '[ $(v hwmon1/pwm1_auto_point1_pwm) = 255 ] && now "Full Speed" && grep -q "^preset.balanced=full" $w/kept'; "$b" use mine; is "and back to its curve" '[ $(v hwmon1/pwm1_auto_point3_pwm) = 150 ] && now "My Settings"'
"$b" use auto; is "a laptop automatic" '[ $(v hwmon1/pwm1_enable) = 2 ] && ! grep -qE "^(curve|flat)" $w/kept'
! grep -qE 'runtime error|Sanitizer' $w/log && echo "PASS: nothing wrong with its memory" || { grep -m5 -E 'runtime error|Sanitizer' $w/log; bad=1; }; exit $bad
