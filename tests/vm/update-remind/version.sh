# a new Argonix is announced by its number and a click opens Software Update. The first word of /out/part: new, known (was announced) or after (another one was). Runs with run.py --systemd --file
P=$(cat /out/part); while [ ! -d /home/tester ]; do sleep .1; done; mkdir -p /home/tester/.config /var/lib/argonix/update
case $P in known) v=r132 ;; after) v=r131 ;; *) v= ;; esac
[ -z "$v" ] || python3 -I -c "import plistlib,time; plistlib.dump({'Said':'available','SaidAt':time.time(),'SaidVersion':'$v'},open('/home/tester/.config/org.argonix.update.plist','wb'))"
chown -R tester: /home/tester/.config
echo "{\"checked\":$(date +%s),\"packages\":[{\"repo\":\"argon\",\"name\":\"argonix\",\"version\":\"26.5.r132.gabcdef0-1\",\"had\":\"26.5.r131.g78c63f9-1\",\"size\":16100000},{\"repo\":\"extra\",\"name\":\"mesa\",\"version\":\"1:26.4-1\",\"had\":\"1:26.3-1\",\"size\":31000000}]}" > /var/lib/argonix/update/state; chmod 644 /var/lib/argonix/update/state
said=no; for i in $(seq 240); do if a=$(pgrep -af 'bin/argonix-update-notify '); then said=yes; echo "$a" | head -1; break; fi; sleep .25; [ $i != 236 ] || break; done
want=yes; [ $P != known ] || want=no; [ $said = $want ] && echo "PASS: $P, announced: $said" || echo "FAIL: $P, announced: $said"
touch /out/1; for i in $(seq 40); do pgrep -x Settings > /dev/null && { echo "PASS: a click opened Settings"; break; }; sleep .25; done; echo done
