[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# in the guest, results in /out/result: an Argon program's notifications, then Settings' page
exec > /out/result 2>&1
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: '$2', not '$3'"; fi; }
a=/tmp/Notifier.app/Contents; mkdir -p $a/MacOS; cp /out/notifier $a/MacOS/Notifier; chmod 755 $a/MacOS/Notifier; cp /out/Info.plist $a/
LD_LIBRARY_PATH=/argon/lib:/argon/objc/lib $a/MacOS/Notifier & sleep 9.5
cat /out/own
ok "an Argon program hears of its delivery" "$(grep -c 'delivered Argon one' /out/own)" 1
ok "a reply comes back to it" "$(grep -c "Argon one type 3 presented 1 reply 'hi'" /out/own)" 1
ok "a planned one comes at its time" "$(grep -c 'delivered Argon later' /out/own)" 1
notify-send -a Mail Hello there; notify-send -a Chat Hello too
/argon/Applications/Settings.app/Contents/MacOS/Settings & for i in $(seq 120); do [ -f /out/chosen.png ] && break; sleep .1; done; sleep .3
# run.py has switched Mail off, and Chat to Notification Center only and silent
: > /out/played; busctl --user --json=short --match "type='signal',interface='org.freedesktop.Notifications'" monitor > /tmp/signals 2>/dev/null & sleep .4
m=$(notify-send -p -a Mail -h string:sound-name:bell No 'not at all'); notify-send -a Chat -h string:sound-name:bell Silent 'only kept'; notify-send -a Other -h string:sound-name:bell Yes 'as ever'; sleep .9
titles() { python3 -c "import plistlib,os;print(sum(n['title']=='$1' for n in plistlib.load(open(os.environ['HOME']+'/.local/state/argon/notifications.plist','rb'))['notes']))"; }
ok "a program switched off gets none" "$(titles No)" 0
ok "and is told" "$(grep -c "\[$m,4\]" /tmp/signals)" 1
ok "one kept to Notification Center is there" "$(titles Silent)" 1
ok "only the one without choices plays its sound" "$(grep -c Nudge /out/played)" 1
touch /out/later; sleep 2
ok "no call goes nowhere" "$(grep -c PD-UNRECOGNIZED /out/result)" 0
echo done
