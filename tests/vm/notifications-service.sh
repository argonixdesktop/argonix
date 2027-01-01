[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# the notification service as programs see it, results in /out/result
exec > /out/result 2>&1
c="busctl --user --json=short call org.freedesktop.Notifications /org/freedesktop/Notifications org.freedesktop.Notifications"
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: '$2', not '$3'"; fi; }
for i in $(seq 50); do $c GetServerInformation > /dev/null 2>&1 && break; sleep .1; done
ok "it is Argonix's" "$($c GetServerInformation | grep -c '"Argonix"')" 1
busctl --user --json=short --match "type='signal',interface='org.freedesktop.Notifications'" monitor > /tmp/signals 2>/dev/null & m=$!; sleep .5
closed() { grep NotificationClosed /tmp/signals | grep -c "\[$1,$2\]"; }
a=$(notify-send -p first body); b=$(notify-send -p second); ok "ids count up" $b $((a + 1))
ok "replacing keeps the id" "$(notify-send -p -r $a changed)" $a
$c CloseNotification u $a > /dev/null; sleep .3; ok "closed by its program" "$(closed $a 3)" 1
$c CloseNotification u 4242 > /dev/null 2>&1; ok "closing one that is not there is no error" $? 0
t=$(notify-send -p -e -t 1000 passing); n=$(notify-send -p -t 1000 kept); sleep 3
ok "a transient one ends with its banner" "$(closed $t 1)" 1; ok "another waits in Notification Center" "$(closed $n 1)" 0
# broken input: a wrong image, wrong types, an odd action, much text
$c Notify 'susssasa{sv}i' x 0 '' broken '' 1 odd 3 image-data '(iiibiiay)' 4000 4000 1 true 8 4 2 1 2 urgency s high x-own i 5 -- -1 > /dev/null; ok "a picture that lies about its size" $? 0
notify-send "$(head -c 60000 /dev/zero | tr '\0' x)" "$(head -c 90000 /dev/zero | tr '\0' 'y ')"; ok "much text" $? 0
for i in $(seq 230); do notify-send -u low "flood $i"; done; sleep .5
ok "old ones go when there are too many" "$(grep NotificationClosed /tmp/signals | grep -c ',4\]' | sed 's/^[1-9][0-9]*$/some/')" some
ok "it still answers" "$($c GetServerInformation | grep -c '"Argonix"')" 1
# Settings says so when Glass is changed, here before Notification Center was ever open
p=$(pidof NotificationCenter); /out/post org.puredarwin.Glass.changed; sleep 1
ok "Glass changes before it was ever open" "$(pidof NotificationCenter)" "$p"
kill $m; grep -i 'exited' /out/logs/NotificationCenter.log && echo "FAIL: it ended on the way" || echo "PASS: it ran through"; echo done
