# folders shared by another computer, see run.sh. Runs as root beside the session
M=/run/media/tester; ok() { if eval "$2"; then echo "PASS: $1"; else echo "FAIL: $1"; fi; }
until_() { for i in $(seq 200); do eval "$1" && return 0; sleep .2; done; return 1; }
sed 's|/usr/lib/argonix|/argon|' /out/org.argonix.policy > /usr/share/polkit-1/actions/org.argonix.policy
mkdir -p /usr/vmkey /run/systemd/system/systemd-creds@.service.d
# systemd keeps no key in memory, where /var of the VM is
printf '[Service]\nEnvironment=SYSTEMD_CREDENTIAL_SECRET=/usr/vmkey/credential.secret\n' > /run/systemd/system/systemd-creds@.service.d/vm.conf; systemctl daemon-reload
modprobe cifs; . /out/nas.sh
grep -q ^avahi: /etc/passwd || { echo 'avahi:x:975:975::/:/usr/bin/nologin' >> /etc/passwd; echo 'avahi:x:975:' >> /etc/group; }
systemctl start avahi-daemon; systemctl is-active avahi-daemon
while ! pgrep -x Finder > /dev/null; do sleep .2; done
ok "Avahi hears the NAS" 'until_ "timeout 5 avahi-browse -rpt _smb._tcp | grep -q ^=.*10.9.0.2"'
timeout 5 avahi-browse -rpt _smb._tcp
touch /out/1
# in the person's own session, where polkit lets them mount
cat > /tmp/as.sh <<'S'
S=/argon/bin/argonix-share
ok() { if eval "$2"; then echo "PASS: $1"; else echo "FAIL: $1"; fi; }
code() { "$@" < /dev/null > /tmp/said 2> /tmp/why; local r=$?; [ $r = 0 ] || cat /tmp/why; echo "$r" > /tmp/rc; }
code $S list mynas.local 10.9.0.2; cat /tmp/said; ok "a guest sees the folders" 'grep -q ^Movies /tmp/said && grep -q ^Private /tmp/said && ! grep -q IPC /tmp/said'
code $S list mynas.local -; ok "its name is found on the network" 'grep -q ^Movies /tmp/said'
code $S connect mynas.local 10.9.0.2 Private; ok "a folder with a password asks for one" '[ $(cat /tmp/rc) = 3 ]'
printf 'ann\nwrong\nkeep' | $S connect mynas.local 10.9.0.2 Private; ok "a wrong password is refused" "[ $? = 3 ]"; ok "and not kept" '[ ! -e ~/.local/share/argonix/servers/mynas.local.cred ]'
code $S connect mynas.local 10.9.0.2 Nothing; ok "a folder that is not there is said so" '[ $(cat /tmp/rc) = 5 ]'
code $S connect 10.9.0.77 - Movies; ok "a computer that is not there too" '[ $(cat /tmp/rc) = 4 ]'
printf 'ann\nan,pass\nkeep' | $S connect mynas.local 10.9.0.2 Private; ok "the right one opens it" 'grep -q secret /run/media/tester/Private/secret.txt'
ok "it can be written to" 'echo x > /run/media/tester/Private/new.txt'
ok "the password is kept, and not in the clear" '[ -s ~/.local/share/argonix/servers/mynas.local.cred ] && ! grep -q an,pass ~/.local/share/argonix/servers/mynas.local.cred'
ok "nor in the list of mounts" '! grep -q an,pass /proc/self/mountinfo'
$S disconnect /run/media/tester/Private; ok "it is taken off" '! grep -q cifs /proc/self/mountinfo && [ ! -e /run/media/tester/Private ]'
code $S connect mynas.local 10.9.0.2 Private; ok "the kept password opens it again" '[ $(cat /tmp/rc) = 0 ]'
$S disconnect /run/media/tester/Private
$S disconnect /home 2> /dev/null; ok "nothing else is taken off" "[ $? != 0 ]"
rm ~/.local/share/argonix/servers/mynas.local.cred
S
ok "not as root without being asked" '! /argon/bin/argonix-share unmount /home 2> /dev/null'
su - tester -c "XDG_RUNTIME_DIR=/run/user/1000 systemd-run --user --wait --pipe --quiet bash /tmp/as.sh" 2>&1
touch /out/2
until_ '[ -e /out/ui.png ]'; grep media /proc/self/mountinfo; coredumpctl --no-pager 2>&1 | tail -2
echo done
