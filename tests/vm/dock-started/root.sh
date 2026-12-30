# run with: run.sh OUTDIR
h=/home/tester; a=$h/.local/share/applications; mkdir -p $h/Desktop $a /etc/argonix; echo text > $h/Desktop/notes.txt
entry() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=%s\nMimeType=%s\n' "$2" "$3" "$4" > "$a/$1.desktop"; }
entry writer 'A Writer' '/usr/bin/tee /tmp/writer %f' 'text/plain;'
entry other 'Some Other' '/usr/bin/true %f' 'application/x-other;'
entry links 'Only Links' '/usr/bin/true %U' 'x-scheme-handler/steam;'
echo /Applications/Utilities/Disks.app > /etc/argonix/dock
ln -s /argon/Applications/Calculator.app $h/Desktop/Calculator.app; update-desktop-database $a; chown -hR tester:tester $h
until_() { for i in $(seq 100); do eval "$1" && return 0; sleep .2; done; return 1; }
check() { until_ "$2" && echo "PASS: $1" || echo "FAIL: $1"; }
systemctl start udisks2
while ! pgrep -u tester -x bash > /dev/null; do sleep .2; done; pkill -x Dock; sleep 5; touch /out/ready
ignored() { local m; m=$(awk '/SigIgn/{print $2}' /proc/$1/status) && [ $(( 0x$m >> 16 & 1 )) = 1 ]; }
check 'Disks was started by the Dock' 'p=$(pgrep -x Disks) && [ "$(ps -o comm= -p $(ps -o ppid= -p $p))" = Dock ]'
check 'it learns how its helpers end' 'p=$(pgrep -x Disks) && ! ignored $p'
check 'the Dock itself still collects by ignoring' 'ignored $(pgrep -o -x Dock)'
sleep 3; touch /out/disks-up
until_ '[ -e /out/with.png ]'; check 'a file is opened with the chosen program' '[ -e /tmp/writer ]'
check 'Finder starts an app' 'p=$(pgrep -x Calculator) && [ "$(ps -o comm= -p $(ps -o ppid= -p $p))" = Finder ]'
pkill -x Calculator; sleep 1; check 'an app that ended leaves nothing behind' '! pgrep -x Calculator > /dev/null && ! ps -eo stat= | grep -q ^Z'
ps -eo pid,ppid,stat,comm | grep -E ' Z|Calc'; touch /out/all
