# what wakes the desktop's programs while nobody does anything, and the pictures their windows keep. Runs as root beside the
# session with run.py --systemd --file, no step may touch anything. Results in /out/root.log. Takes 45 s
while ! pgrep -x Terminal > /dev/null; do sleep .2; done
pids() { for d in /proc/[0-9]*; do case "$(readlink $d/exe)" in /argon/*|/usr/lib/argonix/*) echo ${d#/proc/};; esac; done; }
pictures() { for p in $(pids); do [ "$(cat /proc/$p/comm)" = neuswc ] || awk '/^[0-9a-f]+-[0-9a-f]+ /{on=/\/wsf\./} on && /^Rss:/{s+=$2} END{print s+0}' /proc/$p/smaps; done | awk '{s+=$1} END{printf "%d", s/1024}'; }
sleep 4; echo "pictures handed over: $(pictures) MB at first"
sleep 16; echo "pictures handed over: $(pictures) MB at rest"
count() { for p in $(pids); do echo "$p $(cat /proc/$p/task/*/status 2>/dev/null | awk '/^voluntary/{s+=$2} END{print s+0}')"; done | sort; }
count > /tmp/a; sleep 10; count > /tmp/b
join /tmp/a /tmp/b | while read p a b; do echo "$(( (b - a) / 10 )) wakeups a second: $(cat /proc/$p/comm)"; done | sort -rn > /tmp/w
cat /tmp/w
# the menu bar and the Dock look at the running programs once a second, Finder at the disks every other one
awk '{ if ($1 > ($5 ~ /MenuBar|Dock/ ? 20 : $5 ~ /Finder/ ? 5 : 3)) { print "FAIL: " $0; bad = 1 } } END { if (!bad) print "PASS: nothing wakes without a reason" }' /tmp/w
echo done
