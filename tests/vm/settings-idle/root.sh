# what pages of Settings cost while nothing happens, with a Bluetooth adapter that is not there (bluez.c), and the model of made-up machines (model.c).
# Runs with run.py --systemd --file for this and both programs
/out/bluez > /out/bluez.txt 2>&1 &
dbus-send --system --type=method_call --print-reply --dest=org.freedesktop.DBus / org.freedesktop.DBus.NameHasOwner string:org.bluez > /dev/null; export LD_LIBRARY_PATH=/argon/lib
d=/sys/class/dmi/id; fake() { umount $d/product_name $d/sys_vendor $d/board_name $d/board_vendor $d/product_version 2>/dev/null; for x in "product_name=$1" "sys_vendor=$2" "board_name=$3" "board_vendor=$4" "product_version=$5"; do echo "${x#*=}" > /tmp/${x%%=*}; mount --bind /tmp/${x%%=*} $d/${x%%=*}; done; /out/model; }
fake iMac12,2 "Apple Inc." Mac-942B59F58194171B "Apple Inc." 1.0; fake "HP Laptop 15-bw0xx" HP 8330 HP Type1; fake "To be filled by O.E.M." "To be filled by O.E.M." "B450M DS3H" "Gigabyte Technology Co., Ltd." ""; fake 20XW004 LENOVO 20XW004 LENOVO "ThinkPad X1"; unset LD_LIBRARY_PATH
until u=$(pgrep -xo Dock) && [ -n "$u" ]; do sleep .3; done; sleep 3
e=$(tr '\0' '\n' < /proc/$u/environ | grep -E '^(WAYLAND_DISPLAY|XDG_|DBUS_|ARGON|HOME|PATH|LANG|FONTCONFIG|LD_)'); w=$(stat -c %u /proc/$u)
for pane in bluetooth; do
setpriv --reuid $w --regid $(stat -c %g /proc/$u) --init-groups env -i $e PD_SETTINGS_TRACE=1 /argon/Applications/Settings.app/Contents/MacOS/Settings $pane > /out/$pane.txt 2>&1 &
sleep 6; p=$(pgrep -x Settings); t() { sed 's/.*) //' /proc/$p/stat | awk '{print $12+$13}'; }; n=$(grep -c 'draw ' /out/$pane.txt); x=$(t); sleep 6; y=$(t); echo "$pane $(( (y-x)*10/6 )) tenths of a percent, $(( $(grep -c 'draw ' /out/$pane.txt) - n )) full draws in 6 s"
[ $pane != bluetooth ] || { touch /out/shot; sleep 4; }
kill $p; sleep 1; done; echo done
