# the pictures of windows go with their program, however it ends. Runs as root beside the session with
# run.py --systemd --file root.sh done:40
until pgrep -x MenuBar > /dev/null && pgrep -x Terminal > /dev/null; do sleep .3; done; sleep 5
mb() { echo "$(( $(awk '/^Shmem:/{print $2}' /proc/meminfo) / 1024 ))"; }
names() { ls /dev/shm | grep -c '^pd\.\|^wsf\.'; }
a=$(mb); echo "$a MB of pictures, $(names) with a name"
for i in 1 2 3 4; do pkill -KILL -x Dock; sleep 1; until pgrep -x Dock > /dev/null; do sleep .2; done; sleep 3; done; pkill -KILL -x Terminal; sleep 4
b=$(mb); echo "$b MB after the Dock was killed four times and Terminal once, $(names) with a name"
[ "$(names)" = 0 ] && [ $b -le $((a + 12)) ] && echo "PASS: nothing is left behind" || echo "FAIL: pictures are left behind"
echo done
