# finds, adds, uses and removes a printer. The printer is CUPS' own imitation of one. Runs as root beside the session: run.sh OUTDIR
b=/argon/bin; ok() { echo "PASS: $1"; }; no() { echo "FAIL: $1"; }; want() { if eval "$2" > /tmp/o 2>&1; then ok "$1"; else no "$1"; head -c 900 /tmp/o; fi; }
# cupsd and what sends to printers belong to root alone, this computer's cannot be read from here: the package has them
mkdir -p /tmp/cups/usr/lib; cp -r /usr/lib/cups /tmp/cups/usr/lib/ 2> /dev/null; rm -rf /tmp/cups/usr/lib/cups/backend; bsdtar -xf /out/cups-*.pkg.tar.zst -C /tmp/cups; for f in /usr/bin/cupsd /usr/lib/cups; do mount --bind /tmp/cups$f $f; done
mkdir -p /home/tester/.config /etc/cups/ppd /etc/cups/ssl /var/spool/cups/tmp /var/cache/cups /var/log/cups /run/cups/certs; chown -R root:cups /etc/cups /var/spool/cups /var/cache/cups /run/cups; chmod 770 /var/spool/cups/tmp /var/cache/cups; chmod 1770 /var/spool/cups/tmp
printf 'SystemGroup sys root wheel\nUser cups\nGroup cups\n' > /etc/cups/cups-files.conf
printf 'Listen localhost:631\nListen /run/cups/cups.sock\nBrowsing No\nDefaultAuthType Basic\nIdleExitTimeout 60\n<Location />\n  Order allow,deny\n  Allow localhost\n</Location>\n<Policy default>\n  JobPrivateAccess default\n  <Limit CUPS-Add-Modify-Printer CUPS-Delete-Printer CUPS-Set-Default>\n    AuthType Default\n    Require user @SYSTEM\n    Order deny,allow\n  </Limit>\n  <Limit All>\n    Order deny,allow\n  </Limit>\n</Policy>\n' > /etc/cups/cupsd.conf
# Settings opens with its page of printers
python3 -I -c "import plistlib; plistlib.dump({'OpenPane': 'printers'}, open('/home/tester/.config/org.puredarwin.Settings.plist', 'wb'))"; chown tester: /home/tester/.config /home/tester/.config/org.puredarwin.Settings.plist
# an installed system asks the local network for it, through nss-mdns
echo "127.0.0.1 $(cat /proc/sys/kernel/hostname).local" >> /etc/hosts; ip link set lo up; systemctl start dbus avahi-daemon cups.socket cups 2>&1 | head -5; systemctl is-active -q cups || journalctl -u cups -n 8 --no-pager
mkdir -p /tmp/spool; chmod 777 /tmp/spool; echo '#!/bin/sh
cp "$1" /tmp/spool/printed; exit 0' > /tmp/print; chmod 755 /tmp/print
su tester -c 'cd /tmp; ippeveprinter -v -p 8631 -d /tmp/spool -k -c /tmp/print -M Example -m "Laser 9" -f application/pdf,image/pwg-raster,image/urf "Example Laser" > /tmp/ipp.log 2>&1 &'; sleep 2
systemctl is-active avahi-daemon cups; "$b/argonix-printers" nearby; echo; head -c 300 /tmp/ipp.log
want "nearby finds it" "$b/argonix-printers nearby | grep -q 'Example Laser'"
# the imitation takes only its number for an address, and no name
a=ipp://127.0.0.1:8631/ipp/print
touch /out/near
want "it is added" "$b/argonix-printers add '$a' 'Example Laser'"
"$b/argonix-printers" list; echo
want "and is the default" "$b/argonix-printers list | grep -q '\"default\":true'"
want "not nearby any more" "! $b/argonix-printers nearby | grep -q 'Example Laser'"
touch /out/added; echo hello > /tmp/h.txt; chmod 644 /tmp/h.txt
want "a person prints" "su tester -c 'lp /tmp/h.txt'"; for i in $(seq 60); do [ -s /tmp/spool/printed ] && break; sleep .3; done
want "it came out" "[ -s /tmp/spool/printed ]"
[ -s /tmp/spool/printed ] || { lpstat -t; tail -5 /tmp/ipp.log; }
# what waits: a printer that is stopped keeps three documents, each is held, let go and taken away by the person it belongs to
q() { su tester -c "$b/argonix-printers $*"; }; field() { q jobs | python3 -I -c "import json, sys; print(*[j['$1'] for j in json.load(sys.stdin)])"; }
for i in $(seq 40); do [ -z "$(field job)" ] && break; sleep .3; done
want "the printer is stopped" "$b/argonix-printers pause Example_Laser && $b/argonix-printers list | grep -q '\"state\":\"stopped\"\|\"state\":\"paused\"'"; "$b/argonix-printers" list; echo
want "only by an administrator" "! q resume Example_Laser"
rm -f /tmp/spool/printed; for n in Letter Report Tickets; do su tester -c "lp -t $n /tmp/h.txt" > /dev/null; done; q jobs; echo
want "three documents wait" "[ \$(field job | wc -w) = 3 ]"; set -- $(field job)
want "one is held" "q hold $1 && field state | grep -q held"; want "and let go" "q release $1 && ! field state | grep -q held"
want "one is taken away" "q cancel $2 && [ \"\$(field job)\" = '$1 $3' ]"; q hold $3
touch /out/queued; while [ ! -e /out/queue.png ]; do sleep .3; done
want "the printer goes on" "$b/argonix-printers resume Example_Laser"; for i in $(seq 40); do [ -s /tmp/spool/printed ] && break; sleep .3; done
want "with the one that was not held" "[ -s /tmp/spool/printed ] && sleep 2 && [ \"\$(field job)\" = '$3' ]"
want "the rest is cleared" "$b/argonix-printers clear Example_Laser && [ -z \"\$(field job)\" ]"
want "only an administrator removes" "! su tester -c '$b/argonix-printers remove Example_Laser'"
while [ ! -e /out/shown.png ]; do sleep .3; done
want "it is removed" "$b/argonix-printers remove Example_Laser && [ \"\$($b/argonix-printers list)\" = '[]' ]"
echo done
