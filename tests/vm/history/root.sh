# argonix-history on a real btrfs, runs as root in the VM, see run.sh
H=/tmp/argonix-history; cp /out/argonix-history $H; chmod 755 $H; S=/run/argonix-history; me=/home/tester
ok() { if eval "$2"; then echo "PASS: $1 ($SECONDS s)"; else echo "FAIL: $1 ($SECONDS s): $(tail -c 300 /tmp/why)"; fi; }
r() { "$H" "$@" 2> /tmp/why; }
as() { local u=$1; shift; setpriv --reuid="$u" --regid="$(id -g "$u")" --init-groups env HOME="/home/$u" XDG_DATA_HOME="/home/$u/.local/share" "$@"; }
t() { as tester "$H" "$@" 2> /tmp/why; }
J() { python3 -c "import json,sys; j=json.load(sys.stdin); print($1)"; }
D=$(lsblk -dbnro NAME,SIZE | awk '$2 == 3221225472 {print "/dev/" $1; exit}'); echo "drive $D"
ok "without btrfs it does nothing" 'r tick && ! r keep && [ "$(t state | J "j[\"possible\"]")" = False ] && ! findmnt $S > /dev/null'
mkdir -p /run/test-disk; mkfs.btrfs -q "$D"; mount "$D" /run/test-disk; btrfs -q subvolume create /run/test-disk/@home; umount /run/test-disk; mount -o subvol=/@home "$D" /home
findmnt -t btrfs /home > /dev/null || { echo "FAIL: no btrfs to test on"; echo done; exit; }
for u in tester other; do install -d -m700 -o $u -g $u /home/$u; done
as tester sh -c "echo one > $me/a.txt; mkdir $me/dir $me/Games; echo big > $me/Games/big; echo in > $me/dir/x; echo pw > $me/secret"; echo hidden | as other tee /home/other/private > /dev/null
# as it runs on a computer: by its timer's service, and seen from outside of it
sed "s|/usr/lib/argonix/bin/argonix-history|$H|" /out/argonix-history.service > /run/systemd/system/argonix-history.service; cp /out/argonix-history.timer /run/systemd/system/; systemctl daemon-reload
ok "the service keeps the first hour, and everybody sees it" 'systemctl start argonix-history.service 2> /tmp/why && [ "$(ls $S | wc -l)" = 1 ]'
ok "the timer runs" 'systemctl start argonix-history.timer 2> /tmp/why && systemctl is-active -q argonix-history.timer && systemctl list-timers --all | grep -q argonix-history'
systemctl stop argonix-history.timer
ok "not again before the hour is over" 'r tick && [ "$(ls $S | wc -l)" = 1 ]'
sleep 1.1; as tester sh -c "echo two > $me/a.txt; rm -r $me/dir"; ok "one more when asked" 'r keep && [ "$(ls $S | wc -l)" = 2 ]'
sleep 1.1; as tester sh -c "echo three > $me/a.txt"; r keep
ok "a person sees both earlier versions" '[ "$(t versions $me/a.txt | J "len(j)")" = 2 ]'
v=$(t versions $me/a.txt | J 'j[-1]["snapshot"]'); p=$(t versions $me/a.txt | J 'j[-1]["path"]')
ok "and can read them" '[ "$(as tester cat "$p")" = one ]'
ok "not those of somebody else" '! as tester cat $S/$v/other/private 2> /dev/null && [ "$(t versions /home/other/private)" = "[]" ]'
ok "nobody can change them" '! touch "$p" 2> /dev/null && ! as tester rm -f "$p" 2> /dev/null && [ "$(cat "$p")" = one ]'
ok "the whole disk is not open to anybody" '! findmnt /run/argonix-history-disk > /dev/null && [ -z "$(ls /run/argonix-history-disk)" ]'
ok "an earlier version comes back" 't restore $v $me/a.txt > /dev/null && [ "$(cat $me/a.txt)" = one ] && [ "$(stat -c %U $me/a.txt)" = tester ]'
ok "the one of now is in the Trash" '[ "$(cat $me/.local/share/Trash/files/a.txt)" = three ]'
ok "a copy lies beside it" 'c=$(t copy $v $me/a.txt) && [ "$(cat "$c")" = one ] && [ "$(dirname "$c")" = $me ]'
ok "a deleted folder is found and comes back" '[ "$(t deleted $me | J "[x[\"name\"] for x in j]")" = "['"'dir'"']" ] && t restore $v $me/dir > /dev/null && [ "$(cat $me/dir/x)" = in ]'
ok "a person cannot make or remove any" '! t keep && ! t clear && ! t inside clear && [ "$(ls $S | wc -l)" = 3 ]'
# what old ones look like: snapshots with names of long ago
mount "$D" -o subvolid=5 /run/test-disk; now=$(date +%s); for d in 2 2 40 41 400; do n=$((now - d * 86400 - RANDOM % 600)); btrfs -q subvolume snapshot -r /run/test-disk/@home /run/test-disk/@history/$n; done; ls /run/test-disk/@history | wc -l
r keep; n=$(ls /run/test-disk/@history); ok "old ones are thinned out" '[ "$(for x in $n; do [ $x -lt $((now - 365 * 86400)) ] && echo; done | wc -l)" = 0 ] && [ "$(for x in $n; do [ $x -lt $((now - 86400)) ] && echo; done | wc -l)" -le 3 ]'
set_() { r set "$@" && t state | J "$n"; }
ok "how often and how long can be chosen" 'n="j[\"every\"], j[\"daily\"], j[\"weekly\"], j[\"free\"]"; [ "$(set_ every 15 daily 0 weekly 0 free 5)" = "15 0 0 5" ]'
ok "and what no longer fits is gone at once" '[ "$(for x in $(ls $S); do [ $x -lt $((now - 86400)) ] && echo; done | wc -l)" = 0 ] && [ "$(ls $S | wc -l)" -ge 1 ]'
ok "a number that makes no sense is refused" '! r set all 0 && ! r set every 1 && ! r set nothing 5 && ! t set all 2'
# a link where a folder was must not lead out of the snapshot
mkdir -p /tmp/outside/deep; echo stay > /tmp/outside/deep/file; as tester sh -c "ln -s /tmp/outside $me/way"; sleep 1.1; r keep
ok "a link on the way is not followed" 'mkdir $me/w2 && rm $me/way && mkdir $me/way && r without $me/way/deep && [ -s /tmp/outside/deep/file ] && [ -L $S/$(ls $S | tail -1)/tester/way ]'
ok "a folder can be left out, also of those there are" '[ -s $S/$(ls $S | tail -1)/tester/Games/big ] && r without $me/Games && ! ls -d $S/*/tester/Games > /dev/null 2>&1 && [ -s $me/Games/big ]'
sleep 1.1; as tester sh -c "echo four > $me/a.txt"
ok "and of new ones, the rest is in them" 'r keep && l=$S/$(ls $S | tail -1)/tester && [ ! -e $l/Games ] && [ "$(cat $l/a.txt)" = four ]'
ok "they stay read only" '[ "$(for x in /run/test-disk/@history/*; do btrfs property get -t subvol $x ro; done | sort -u)" = ro=true ]'
ok "and kept again" 'sleep 1.1; r with $me/Games && r keep && [ -s $S/$(ls $S | tail -1)/tester/Games/big ]'
ok "it can be turned off" 'r off && c=$(ls $S | wc -l) && r tick && [ "$(ls $S | wc -l)" = "$c" ] && [ "$(t state | J "j[\"on\"]")" = False ]'
ok "and on again" 'r on && [ "$(t state | J "j[\"on\"]")" = True ]'
c=$(ls $S | wc -l); as tester sh -c "head -c 2500M /dev/zero | tr '\\0' x > /dev/null; head -c 2500M /dev/urandom > $me/big" 2> /dev/null; sync; df -h /home | tail -1
ok "on a full disk the oldest go" 'r tick; [ "$(ls $S | wc -l)" -lt "$c" ] && [ "$(ls $S | wc -l)" -ge 1 ]'
ok "off and nothing left: no snapshots, no mount, no timer" 'systemctl start argonix-history.timer; umount /run/test-disk; r remove && r tick && [ -z "$(ls $S)" ] && ! findmnt $S > /dev/null && ! systemctl is-active -q argonix-history.timer && ! systemctl is-failed -q argonix-history.service'
mount "$D" -o subvolid=5 /run/test-disk; ok "not even the folder for them" '[ ! -e /run/test-disk/@history ]'
rm $me/big; sync; btrfs filesystem sync /home; sleep 1; ok "on again it starts anew" 'r on && [ "$(ls $S | wc -l)" = 1 ] && systemctl is-active -q argonix-history.timer'
ok "all of them can be removed" 'r clear && [ "$(ls $S | wc -l)" = 0 ] && [ -s $me/a.txt ]'
echo done
