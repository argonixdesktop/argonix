#!/bin/bash
# How long argon-display-wait waits for a graphics driver, for made-up computers. No root needed
l=$(realpath "$(dirname "$0")/../../build/src/linux/login/argon-display-wait"); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
sed "s|/sys/class|$T/sys/class|; s|/run/udev|$T/run/udev|; s/seq 150/seq 10/; s/udevadm settle.*sleep 0.5/:/" "$l" > "$T/wait"
[ "$(grep -c "$T\|seq 10)\|{ :; }" "$T/wait")" = 3 ] || { echo "FAIL: argon-display-wait is not as this test knows it"; exit 1; }
# NAME, waits or goes, busy or idle for udev, then CONNECTOR:STATUS each
is() { local name=$1 want=$2 udev=$3 c a got; shift 3; rm -rf "$T/sys" "$T/run"; mkdir -p "$T/sys/class/drm" "$T/run/udev"; [ "$udev" = idle ] || : > "$T/run/udev/queue"
    for c; do mkdir "$T/sys/class/drm/${c%:*}"; echo "${c#*:}" > "$T/sys/class/drm/${c%:*}/status"; done
    a=$(date +%s%3N); sh "$T/wait"; [ $(($(date +%s%3N) - a)) -ge 900 ] && got=waits || got=goes
    if [ $got = $want ]; then echo "PASS $name: $got"; else echo "FAIL $name: $got, not $want"; bad=1; fi; }
is "no driver yet" waits busy
is "the firmware's picture only, drivers on their way" waits busy card0-Unknown-1:connected
is "Intel without a screen, NVIDIA on its way" waits busy card1-DP-1:disconnected card1-DP-2:disconnected
is "screen on NVIDIA, udev still busy" goes busy card1-DP-1:disconnected card2-eDP-1:connected
is "the firmware's picture only, no driver to come" goes idle card0-Unknown-1:connected
is "no display plugged in" goes idle card1-HDMI-A-1:disconnected
is "no graphics card" goes idle
exit $bad
