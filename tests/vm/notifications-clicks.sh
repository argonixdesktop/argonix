[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# in the guest: run.py's clicks answer these, results in /out/result
exec > /out/result 2>&1
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: '$2', not '$3'"; fi; }
sum() { notify-send -a KCalc -h string:desktop-entry:org.kde.kcalc -h string:sound-name:bell "$1" "$2" -A default=Open -A copy=Copy --wait; }
kcalc 2>/dev/null & foot sleep 60 2>/dev/null & sleep 2.5
ok "a click on the banner is the default action" "$(sum One 'click me')" default
ok "its button is the other" "$(sum Two 'copy me')" copy
ok "its close button is none" "$(sum Three 'close me')" ""
sleep .3; ok "each asked for its sound" "$(grep -c Nudge.wav /out/played)" 3
# from here on Do Not Disturb, by a right click on the clock
touch /out/quiet.ready; sleep 2.5; : > /out/played
notify-send -h string:sound-name:bell Quiet "not seen"; notify-send -u critical -h string:sound-name:bell Loud "seen all the same"
sleep .5; ok "Do Not Disturb plays only the critical one's" "$(grep -c Nudge.wav /out/played)" 1
sleep 2.5; mkdir -p $HOME/.config
echo '<?xml version="1.0"?><plist version="1.0"><dict><key>AppleInterfaceStyle</key><string>Dark</string></dict></plist>' > $HOME/.config/.GlobalPreferences.plist
pkill -KILL -f CoreServices/NotificationCenter; sleep 2.5
ok "killed, it is back and counts on" "$(notify-send -p -u critical -i mail-unread Back 'in the dark' -h string:sound-name:x)" 6
: > /out/played; notify-send -h string:sound-name:bell Later quiet; sleep .5
ok "and Do Not Disturb is still on" "$(grep -c Nudge.wav /out/played)" 0
echo done; sleep 20
