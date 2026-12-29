#!/bin/bash
# When Intel's graphics wait until the disk is open: the answer for made-up computers, and what udev makes of the rule for a
# device of this one. Nothing is loaded or changed, no root needed
b=$(realpath "$(dirname "$0")/../../build/src/linux/boot"); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
say() { if [ "$2" = "$3" ]; then echo "PASS $1: $2"; else echo "FAIL $1: $2, not $3"; bad=1; fi; }
# CHASSIS, then VENDOR:BOOT_VGA for each graphics card, - where it has no such file
pc() { rm -rf "$T/s"; mkdir -p "$T"/s/class/dmi/id "$T"/s/bus/pci/devices; echo "$1" > "$T/s/class/dmi/id/chassis_type"; shift; local n=0 g d; for g; do d=$T/s/bus/pci/devices/$((n++)); mkdir "$d"; echo "${g%:*}" > "$d/vendor"; [ "${g#*:}" = - ] || echo "${g#*:}" > "$d/boot_vga"; done; }
is() { say "$1" "$(sh "$b/argonix-gpu-later" "$T/s" 2>&1 | sed 's/^$/usual/' | grep . || echo usual)" "$2"; }
pc 32 0x8086:- 0x10de:1; is "tablet, screen on NVIDIA, Intel no VGA device" later
pc 10 0x8086:0 0x1002:1; is "laptop, screen on AMD" later
pc 10 0x8086:1 0x10de:0; is "laptop, screen on Intel" usual
pc 10 0x8086:1; is "laptop with Intel only" usual
pc 10 0x8086:-; is "laptop with Intel only, no VGA device" usual
pc 3 0x8086:0 0x10de:1; is "desktop" usual
pc 13 0x8086:0 0x1002:1; is "all in one" usual
pc 1; is "virtual machine" usual
rm -r "$T/s/class"; is "a computer that says nothing" usual
# udevadm test runs no programs, to it every answer is empty. So the rule as it is has to change nothing here, and the rest of
# it is looked at without the question. That a real udev asks and listens was seen in a VM, see PORTING_STATUS.md
dev=$(for d in /sys/bus/pci/devices/*; do [ -s "$d/modalias" ] && echo "$d" && break; done); v=$(cat "$dev/vendor"); mkdir "$T/r"
udev() { sed "s/0x8086/$2/;s/0x03\*/*/;$3" "$b/81-argonix-gpu-later.rules" > "$T/r/81-x.rules"
    say "$1" "$(udevadm test -a add -D "$T/r" "$dev" 2>&1 | grep -q '^ *RUN{builtin} : kmod load' && echo loaded || echo left)" "$4"; }
say "udev understands the rule" "$(udevadm verify "$b/81-argonix-gpu-later.rules" > "$T/v" 2>&1 && echo yes || cat "$T/v")" yes
ask='s/PROGRAM==.*RESULT=="later", //'
udev "udev, no answer" "$v" "" loaded; udev "udev, told to wait" "$v" "$ask" left; udev "udev, told to wait, another maker's card" 0xffff "$ask" loaded
exit $bad
