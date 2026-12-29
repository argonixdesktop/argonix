[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# in the guest, results in /out/result: Do Not Disturb by the clock, the schedule
exec > /out/result 2>&1
ok() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: '$2', not '$3'"; fi; }
P="$HOME/.config/org.puredarwin.NotificationCenter.plist"
# the schedule: before its start, in it, after it
mkdir -p "$HOME/.config"; pkill -f CoreServices/NotificationCenter; sleep .3
python3 - "$P" <<'Y'
import plistlib,sys
try: d=plistlib.load(open(sys.argv[1],'rb'))
except OSError: d={}
d.update(QuietScheduled=True,QuietFrom=22*60,QuietTo=7*60); plistlib.dump(d,open(sys.argv[1],'wb'))
Y
quiet() { python3 -c "import plistlib;print(plistlib.load(open('$P','rb')).get('DoNotDisturb',False))"; }
till() { for i in $(seq 60); do [ "$(quiet)" = $1 ] && return; sleep .5; done; }
echo '21:59:50' > /out/time; sleep 2.5; ok "before its hours it is off" "$(quiet)" False
till True; ok "it turns on at its time" "$(quiet)" True
echo '07:00:05' > /out/time; till False; ok "and off at its end" "$(quiet)" False
echo done
