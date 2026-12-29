modprobe uinput
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 3; touch /out/ready
for n in usual fast again; do
    while [ ! -e /out/go-$n.png ]; do sleep .2; done
    if [ $n = again ]; then pkill -9 -x neuswc; sleep 6; touch /out/back; while [ ! -e /out/placed.png ]; do sleep .2; done; fi
    /out/mouse; touch /out/moved-$n
done
cat /home/*/.config/argon/input /root/.config/argon/input 2>/dev/null | grep speed; echo done
