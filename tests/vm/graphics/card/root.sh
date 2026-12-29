[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# two graphics cards, and the display on the one the firmware does not name
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: '$2', not '$3'"; fi; }
ready() { for i in $(seq 150); do pgrep -x neuswc > /dev/null && pgrep -x Dock > /dev/null && pgrep -x MenuBar > /dev/null && return; sleep .2; done; }
ready; sleep 4
p=$(pgrep -x MenuBar); export $(tr '\0' '\n' < /proc/$p/environ | grep '^XDG_RUNTIME_DIR='); u=$(stat -c %u /proc/$p)
# the cards the compositor has open, one for each card with a display, the one it draws on, and the one programs take for the main one
holds() { ls -l /proc/$(pgrep -x neuswc)/fd | grep -o 'card[0-9]*$' | sort -u | xargs; }
# it writes down which cards only get frames brought, below what was written before it was started again
draws() { local b h; h=$(holds); [ "${h#* }" = "$h" ] && { echo "$h"; return; }; b=$(cat "$(readlink /proc/$(pgrep -x neuswc)/fd/2)" | sed -n 's/^.*display .* is on .*\(card[0-9]*\), frames.*/\1/p' | sort -u); holds | tr ' ' '\n' | grep -vxF "${b:-none}" | xargs; }
main() { n=$(/argon/bin/argon-gpu 2> /dev/null | sed -n 's/^.dev.dri.\(renderD[0-9]*\) .*, main.*/\1/p'); basename "$(ls -d /sys/class/drm/$n/device/drm/card*)"; }

# the firmware names the one card, the display hangs on the other
ok "both cards have a display and are open" "$(holds)" "card0 card1"
first=$(draws); ok "it draws on one" "$(main)" "$first"; cat /sys/class/drm/card*/device/boot_vga | xargs echo "$first of 2, the firmware says"
echo disconnected > /tmp/none; for f in /sys/class/drm/$first-*/status; do mount --bind /tmp/none $f; done
kill -SEGV $(pgrep -x neuswc); sleep 3; ready; sleep 4
second=$(draws); ok "only the card with the display is open" "$(holds)" "$second"
[ -n "$second" ] && [ "$second" != "$first" ] && echo "PASS: the desktop starts on the card with the display, $second" || echo "FAIL: on '$second'"
ok "programs take that one for the main one" "$(main)" "$second"
for f in /sys/class/drm/$first-*/status; do umount $f; done
kill -SEGV $(pgrep -x neuswc); sleep 3; ready; sleep 4
ok "between equals the firmware decides" "$(draws) $(main)" "$first $first"
echo done
