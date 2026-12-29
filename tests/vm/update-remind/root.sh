# the message that is left to do, a click on it, and that it is not said twice. Runs with run.py --systemd --file
mkdir -p /var/lib/argonix/update; s=/var/lib/argonix/update/state
until u=$(pgrep -xo MenuBar) && [ -n "$u" ]; do sleep .3; done
echo "{\"checked\":$(date +%s),\"packages\":[],\"after\":{\"need\":\"restart\",\"boot\":\"$(cat /proc/sys/kernel/random/boot_id)\",\"sessions\":[]}}" > $s; chmod 644 $s
for i in $(seq 90); do echo "$(date +%T) notify $(pgrep -fc bin/argonix-update-notify) settings $(pgrep -xc Settings)"; sleep 1; done > /out/seen.txt
