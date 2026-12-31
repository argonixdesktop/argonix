# programs on the display chosen for them, and maximizing on the display a window is on. The second display is 1707 wide. Runs with run.sh
u=$(id -u tester); while ! pgrep -u tester -x Dock > /dev/null; do sleep .2; done; sleep 3
d=$(pgrep -xo Dock); e=$(tr '\0' '\n' < /proc/$d/environ | grep -E '^(WAYLAND_DISPLAY|DISPLAY|XDG_|DBUS_|ARGON|HOME|PATH|LANG|FONTCONFIG|LD_)')
as() { setpriv --reuid "$u" --regid "$u" --init-groups env -i $e "$@"; }
as /argon/bin/argon-displays Virtual-1 at 0,0 , Virtual-2 scale 3 at 1920,0; sleep 1; as /argon/bin/argon-displays; second=$(as /argon/bin/argon-displays | awk '/^[^ ]/ && !/ main /{print $1; exit}'); f=/home/tester/.config/argon/app-displays
as mkdir -p /home/tester/.config/argon; plist=/argon/Applications/Calculator.app/Contents/Info.plist
id=$(python3 -I -c "import plistlib;print(plistlib.load(open('$plist','rb'))['CFBundleIdentifier'])"); printf '%s\tchosen\n%s\t%s\n' $second $second $id | as tee $f > /dev/null
on() { awk '/^on /{s[$2]=1} /^off /{delete s[$2]} END{for (k in s) printf "%s ", k}' $1; }; size() { grep ^size $1 | tail -1; }
check() { eval "$2" && echo "PASS: $1" || echo "FAIL: $1 [$(on $L)$(size $L)]"; }
start() { L=/tmp/$1.txt; mkfifo /tmp/$1.in; as /out/client "${@:2}" < /tmp/$1.in > $L 2>&1 & exec 5<> /tmp/$1.in; sleep 1.5; }
start a chosen; check 'a program opens on its display' '[ "$(on $L)" = "$second " ]'
echo max >&5; sleep 1; check 'it is maximized there' '[ "$(on $L)" = "$second " ] && [[ "$(size $L)" = "size 1707 "* ]]'
echo unmax >&5; sleep 1; echo max >&5; sleep 1; check 'and again' '[ "$(on $L)" = "$second " ] && [[ "$(size $L)" = "size 1707 "* ]]'; exec 5>&-; pkill -x client; sleep .5
start b chosen max; check 'one that starts maximized does so there' '[ "$(on $L)" = "$second " ] && [[ "$(size $L)" = "size 1707 "* ]]'; pkill -x client; sleep .5
start c other; check 'another program opens on the main display' '[ "$(on $L)" != "$second " ] && [ -n "$(on $L)" ]'; pkill -x client; sleep .5
as /argon/Applications/Calculator.app/Contents/MacOS/Calculator > /tmp/calc.txt 2>&1 & sleep 3; touch /out/calculator; sleep 1.5
until_() { for i in $(seq 60); do [ -e /out/$1 ] && return; sleep .2; done; }
until_ menu.png; sleep 1; cat $f; grep -q "$(printf '\t')org.puredarwin.Terminal\|Terminal" $f && echo "PASS: the Dock wrote it down" || echo "FAIL: the Dock wrote nothing"
as /argon/Applications/Utilities/Terminal.app/Contents/MacOS/Terminal > /tmp/t.txt 2>&1 & sleep 3; touch /out/opened; sleep 2; echo done
