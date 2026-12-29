# the picture of a shutdown on displays of different sizes, the way plymouth-reboot.service brings it up. Runs with run.py --login
until pgrep -u tester -x MenuBar > /dev/null; do sleep .2; done; sleep 2
systemctl stop greetd; sleep 1.5; pgrep -l plymouthd; plymouth quit 2> /dev/null; sleep .5
plymouthd --mode=reboot --attach-to-session --pid-file=/run/plymouth/pid; plymouth show-splash; sleep 4; touch /out/up
until [ -e /out/two.png ]; do sleep .2; done; sleep .5; plymouth quit; sleep .7
# the startup's, with the field for a disk's password
plymouthd --mode=boot --attach-to-session --pid-file=/run/plymouth/pid; plymouth show-splash; sleep 2; ps -o time=,rss= -C plymouthd; (plymouth ask-for-password --prompt=x > /dev/null &); sleep 3; touch /out/ask
until [ -e /out/four.png ]; do sleep .2; done; sleep .5; echo done
