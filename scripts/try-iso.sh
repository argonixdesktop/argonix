#!/bin/sh
# The newest live image over the whole screen, started as a USB stick in a throwaway VM. Log in as Live User with: password
# Ctrl+Q puts it away, Shut Down ends it, Restart restarts it. Nothing done in it is kept.
# usage: try-iso.sh [WIDTHxHEIGHT], this screen's own size without it
cd "$(dirname "$0")/.." || exit
iso=$(ls -t build/iso/argonix-*.iso 2> /dev/null | head -1)
[ -n "$iso" ] || { echo "There is no image yet: run scripts/iso.sh" >&2; exit 1; }
size=$1
for d in /sys/class/drm/card*-*; do
    [ -z "$size" ] && [ "$(cat "$d/enabled")" = enabled ] && size=$(head -1 "$d/modes")
done
exec python3 tests/vm/run.py build/run/try-iso --iso "$iso" --gl --window --size "${size:-1920x1080}"
