# run with: run.sh OUTDIR. /home becomes a real btrfs once the session is there
S=/run/argonix-history; b=/argon/bin/argonix-history; me=/home/tester
while ! pgrep -u tester -x bash > /dev/null; do sleep .2; done; sleep 2
D=$(lsblk -dbnro NAME,SIZE | awk '$2 == 3221225472 {print "/dev/" $1; exit}'); mkdir -p /run/test-disk; mkfs.btrfs -q "$D"; mount "$D" /run/test-disk
btrfs -q subvolume create /run/test-disk/@home; cp -a /home/. /run/test-disk/@home/; umount /run/test-disk; mount -o subvol=/@home "$D" /home
mkdir -p $me/Games; echo big > $me/Games/big; chown -R tester:tester $me/Games; $b tick
# the right to do it, for where the programs are in this VM
sed "s|/usr/lib/argonix/|/argon/|" /out/org.argonix.policy > /usr/share/polkit-1/actions/org.argonix.policy; systemctl restart polkit; sleep 1; touch /out/ready
until_() { for i in $(seq 100); do eval "$1" && return 0; sleep .2; done; return 1; }
check() { until_ "$2" && echo "PASS: $1" || echo "FAIL: $1 ($(tr '\n' ' ' < /etc/argonix/history), $(ls $S | wc -l) kept)"; touch /out/step$3; }
check 'how often is a choice' 'grep -qs "^every=180" /etc/argonix/history' 1
check 'a folder is left out' 'grep -q "^without=/home/tester/Games" /etc/argonix/history && ! ls -d $S/*/tester/Games > /dev/null 2>&1 && [ -s $me/Games/big ]' 2
check 'and kept again' '! grep -q ^without /etc/argonix/history' 3
check 'one more now' '[ "$(ls $S | wc -l)" = 2 ]' 4
check 'off, and nothing is left' '[ -e /etc/argonix/history-off ] && [ -z "$(ls $S)" ] && ! findmnt $S > /dev/null' 5
check 'on again, with a first one' '[ ! -e /etc/argonix/history-off ] && [ "$(ls $S | wc -l)" = 1 ]' 6
echo done
