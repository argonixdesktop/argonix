# folders shared with the local network, through argonix-sharing as Files calls it, read back with smbclient. Runs as root beside the
# session: run.py OUTDIR --systemd --file tests/vm/sharing/root.sh done:100
b=/argon/bin; export PKEXEC_UID=$(id -u tester); h=/home/tester; ok() { echo "PASS: $1"; }; no() { echo "FAIL: $1"; }
want() { if eval "$2" > /tmp/o 2>&1; then ok "$1"; else no "$1"; head -c 600 /tmp/o; fi; }
refuse() { if "$b/argonix-sharing" "${@:2}" < /dev/null > /tmp/o 2>&1; then no "$1"; else ok "$1: $(head -c 90 /tmp/o)"; fi; }
ls -l /argon/bin/argonix-sharing > /dev/null || exit
mkdir -p /usr/lib/systemd/system /etc/avahi/services /var/lib/argonix 2> /dev/null; cp /out/argonix-sharing.service /etc/systemd/system/; systemctl daemon-reload
su tester -c "mkdir -p $h/Films/sub $h/Work $h/.secret; echo film > $h/Films/a.txt; echo hidden > $h/Films/.key; echo work > $h/Work/w.txt; ln -s /etc/shadow $h/Films/link"
refuse "not the home folder" add $h Home view everyone
refuse "nothing hidden" add $h/.secret S view everyone
refuse "nothing of the system" add /etc Etc view everyone
refuse "no way around by a link" add $h/Films/link L view everyone
refuse "no name that writes settings" add $h/Films $'x]\npath=/' view everyone
want "Films for everyone, to look at" "$b/argonix-sharing add $h/Films Films view everyone"
sleep 1; systemctl is-active argonix-sharing || journalctl -u argonix-sharing -n 20 --no-pager
s="smbclient -N -m SMB3 //127.0.0.1/Films -c"
want "read without a password" "$s 'get a.txt /tmp/got' && grep -q film /tmp/got"
want "hidden files are not listed" "$s ls | grep -q a.txt && ! $s 'ls' | grep -q '\.key'"
want "nor to be had by name" "! $s 'get .key /tmp/key'"
want "a link out leads nowhere" "! $s 'get link /tmp/link'; [ ! -s /tmp/link ]"
want "nothing can be written" "! $s 'put /tmp/got b.txt'; [ ! -e $h/Films/b.txt ]"
want "Work with a password, to change" "echo secret-word | $b/argonix-sharing add $h/Work Work change password"
sleep 1; w="smbclient -m SMB3 //127.0.0.1/Work"
want "not without one" "! $w -N -c ls"
want "not with a wrong one" "! $w -U tester%wrong -c ls"
want "written with the right one" "$w -U tester%secret-word -c 'put /tmp/got new.txt' && [ \$(stat -c %U $h/Work/new.txt) = tester ]"
want "the first is still there" "$s ls"
"$b/argonix-sharing" list; echo; nft list ruleset 2>/dev/null | grep 445 || echo "firewall: $(/argon/bin/argonix-firewall share on 2>&1 | head -c 300)"
echo "memory: $(systemctl show argonix-sharing -p MemoryCurrent)"
want "Films is taken back" "$b/argonix-sharing remove $h/Films"; sleep 1
want "nobody sees it" "! $s ls"
want "Work is taken back" "$b/argonix-sharing remove $h/Work"
want "nothing runs any more" "! systemctl is-active -q argonix-sharing && [ ! -e /etc/argonix/smb.conf ] && ! nft list ruleset | grep 445"
echo done
