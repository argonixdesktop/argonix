[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# as root before the session: a touchpad
modprobe uinput; /out/touchpad & sleep .3; udevadm settle -t 5
