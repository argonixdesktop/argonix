# the login screen comes at the first try, however late the graphics driver is
for i in $(seq 300); do pgrep -x loginwindow > /dev/null && break; sleep .1; done; sleep 2
pgrep -x loginwindow > /dev/null && echo "PASS: the login screen is there" || echo "FAIL: no login screen"
n=$(journalctl -b -u greetd --no-pager | grep -c 'greeter exited without'); [ "$n" = 0 ] && echo "PASS: at the first try" || echo "FAIL: $n tries failed before"
journalctl -b --no-pager -o short-monotonic | grep -E 'Started Greeter|Initialized (virtio_gpu|simpledrm)|greeter exited|start-limit|repeated too quickly'
ls -l --time-style=full-iso /run/udev/queue 2>&1; systemctl is-active greetd
echo done
