[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# in the guest, results in /out/result: a reply, the touchpad, sound, history
exec > /out/result 2>&1
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: '$2', not '$3'"; fi; }
S="$HOME/.local/state/argon/notifications.plist"; P="$HOME/.config/org.puredarwin.NotificationCenter.plist"
count() { python3 -c "import plistlib;print(sum(n['title']=='$1' for n in plistlib.load(open('$S','rb'))['notes']))"; }
wait_for() { for i in $(seq "$2"); do [ -e "$1" ] && return; sleep .1; done; }
busctl --user --json=short --match "type='signal',interface='org.freedesktop.Notifications'" monitor > /tmp/signals 2>/dev/null &
pipewire 2>/dev/null & sleep .5; wireplumber 2>/dev/null & sleep 1
pw-cli create-node adapter '{ factory.name=support.null-audio-sink node.name=test media.class=Audio/Sink object.linger=true audio.position=[FL FR] }' > /dev/null; sleep .5
# a reply typed into the banner
busctl --user call org.freedesktop.Notifications /org/freedesktop/Notifications org.freedesktop.Notifications Notify 'susssasa{sv}i' Chat 0 '' Anna 'Are you there?' 2 inline-reply Reply 1 x-kde-reply-placeholder-text s 'Message Anna' -- -1 > /dev/null
touch /out/ask; sleep 6
ok "the reply reaches the program" "$(grep NotificationReplied /tmp/signals | grep -c 'yes fine')" 1
# sound, recorded from the output it plays on
timeout 3 pw-record --target test -P '{ stream.capture.sink=true }' /tmp/sound.wav & sleep .8
notify-send -h string:sound-name:bell Ding dong; wait $!
sleep 2
ok "a sound is heard" "$(python3 -c "
import wave,array
w=wave.open('/tmp/sound.wav'); a=array.array('h',w.readframes(w.getnframes())); print('yes' if a and max(map(abs,a))>500 else 'no, peak %d of %d'%(max(map(abs,a),default=0),len(a)))")" yes
# two fingers put a banner away
notify-send -u critical Swipe me; touch /out/swipe.ready; sleep 1.5; touch /out/swipe; sleep 1.5; touch /out/swiped; sleep .5
ok "a swiped one waits in Notification Center" "$(count Swipe)" 1
ok "the file is the person's own" "$(stat -c %a "$S")" 600
pkill -f CoreServices/NotificationCenter; sleep 1.5
notify-send After it; sleep .8; ok "history is there after a restart" "$(count Swipe)" 1
echo done
