[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# protocols of the compositor, results in /out/result
exec > /out/result 2>&1
/out/wayland activate
sleep 3
printf 'middle button' | wl-copy --primary; printf 'clipboard' | wl-copy
a=$(timeout 5 wl-paste --primary -n) b=$(timeout 5 wl-paste -n)
[ "$a" = 'middle button' ] && echo "PASS: primary selection" || echo "FAIL: primary selection '$a'"
[ "$b" = clipboard ] && echo "PASS: clipboard is apart from it" || echo "FAIL: clipboard '$b'"
# idle after 2 s, held off for 10 s by a window
swayidle -w timeout 2 'echo idle $(date +%s.%N)' resume 'echo resumed $(date +%s.%N)' &
sleep 4; date +'input %s.%N'; touch /out/moved; sleep 4; date +'inhibit %s.%N'; /out/wayland inhibit; date +'released %s.%N'; sleep 5
