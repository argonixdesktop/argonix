# argonix-disk and argonix-update as root, /out/part says which part. Each by the program before (/usr/lib/argonix, of this computer) and by the new one (/argon), see run.sh
ok() { if eval "$2"; then echo "PASS $K: $1 ($SECONDS s)"; else echo "FAIL $K: $1 ($SECONDS s)"; fi; }
OLD=/usr/lib/argonix/bin NEW=/argon/bin
# --- the disk, on a file
disk() {
    T=/tmp/$K; mkdir $T
    export ARGONIX_DISK=$T/disk; truncate -s 64M $ARGONIX_DISK; d=$B/argonix-disk; opens() { printf %s "$1" | cryptsetup open --test-passphrase --key-file=- $ARGONIX_DISK 2>/dev/null; }
    printf 'first pass' | cryptsetup luksFormat --batch-mode --type luks2 --pbkdf-memory 65536 --iter-time 200 --key-file=- $ARGONIX_DISK
    r=$(echo 'first pass' | $d recovery); ok "a recovery key comes" "[[ '$r' =~ ^([A-Z2-9]{4}-){5}[A-Z2-9]{4}$ ]] && opens '$r'"
    ok "a wrong password is said so" 'printf "nope\nx\n" | $d password 2>$T/why; [ $? = 3 ] && grep -q neither $T/why && ! echo nope | $d recovery 2>/dev/null'
    ok "none is no password" '! printf "first pass\n\n" | $d password 2>/dev/null && opens "first pass"'
    ok "too long a one is refused" '! printf "first pass\n%0501d\n" 0 | $d password 2>/dev/null'
    printf 'first pass\nzweites ä \n' | $d password; ok "the new password takes the place" '! opens "first pass" && opens "zweites ä " && opens $r'
    echo "${r,,}" | tr - ' ' > $T/typed; echo third >> $T/typed; $d password < $T/typed; ok "the recovery key as typed sets one" '! opens "zweites ä " && opens third && opens $r'
    r2=$(printf third | $d recovery); ok "a new recovery key takes the place" '! opens $r && opens $r2 && opens third'
    r3=$(echo $r2 | $d recovery); ok "one is made with the recovery key too" 'opens $r3 && ! opens $r2 && opens third'
    ok "nothing else is left on it" '[ "$(cryptsetup luksDump --dump-json-metadata $ARGONIX_DISK | jq -c "[(.keyslots|length),(.tokens|length)]")" = "[2,1]" ]'
    # the header the one made is read by the other
    ok "the other program takes it from here" 'r4=$(echo $r3 | $O/argonix-disk recovery) && opens $r4 && ! opens $r3'
    cryptsetup luksKillSlot --batch-mode $ARGONIX_DISK $(printf third | cryptsetup open --test-passphrase -v --key-file=- $ARGONIX_DISK | grep -o '[0-9]*')
    ok "the last key is not thrown away" '! echo $r4 | $d recovery 2>$T/why && grep -q "Set a password" $T/why && opens $r4'
    unset ARGONIX_DISK; ok "no disk is no disk" '! echo x | $d recovery 2>$T/why; grep -q "not encrypted" $T/why && [ "$($d state)" = open ]'
}
command -v jq > /dev/null || jq() { python3 -c 'import json,sys; j=json.load(sys.stdin); print(json.dumps([len(j["keyslots"]),len(j["tokens"])],separators=(",",":")))'; }
P=$(cat /out/part)
if [ $P = disk ]; then (K=old B=$OLD O=$NEW; disk) & (K=new B=$NEW O=$OLD; disk) & wait %1 %2; echo done; exit; fi
# --- updates
dev=$(ls /dev/nvme*n1 | head -1); mkfs.ext4 -q $dev; mount -t tmpfs -o mode=755 tmpfs /opt; mkdir -p /etc/pacman.d/hooks; ln -s /dev/null /etc/pacman.d/hooks/00-argonix-snapshot.hook # there is no disk to make a snapshot of
 mkdir -p /run/v /var/cache/pacman/pkg /var/lib/argonix /var/lib/pacman; mount $dev /run/v; mkdir /run/v/{cache,own}; mount --bind /run/v/cache /var/cache/pacman/pkg; mount --bind /run/v/own /var/lib/argonix
modprobe virtio_net; sleep 1; n=$(ls /sys/class/net | grep -v lo | head -1); ip addr add 10.0.2.15/24 dev $n; ip link set $n up; ip route add default via 10.0.2.2; rm -f /etc/resolv.conf; echo nameserver 10.0.2.3 > /etc/resolv.conf
rm -rf /etc/pacman.d/gnupg; pacman-key --init > /dev/null 2>&1; pacman-key --populate > /dev/null 2>&1
S=/var/lib/argonix/update/state; J() { python3 -c "import json;s=json.load(open('${2:-$S}'));print($1)"; }
older() { # as if these two were installed long ago, and all others never changed
    rm -rf /var/lib/pacman/local; tar -C /var/lib/pacman -xf /out/local.tar; rm -rf /var/lib/argonix/update /var/cache/pacman/pkg/* /run/argonix-update /etc/argonix/dock /etc/xdg/mimeapps.list
    for p in nano google-chrome; do d=$(ls -d /var/lib/pacman/local/$p-[0-9]*); v=${d##*/$p-}; sed -i "s/^$v\$/1.0-1/" $d/desc; mv $d /var/lib/pacman/local/$p-1.0-1; done
    grep -v CheckSpace /out/pacman.conf > /etc/pacman.conf; pacman -Qq | grep -vxE 'nano|google-chrome' | sed 's/^/IgnorePkg = /' > /tmp/still; sed -i '/^\[options\]/r /tmp/still' /etc/pacman.conf; }
update() {
    older; u=$B/argonix-update
    mkdir -p /etc/argonix; echo 'source=ext::sh -c id' > /etc/argonix/update; $u check 2>/dev/null; ok "an address that is none" '[ $? = 1 ] || [ "$(J "s[\"trouble\"]")" = source ]'; rm /etc/argonix/update
    ip link set $n down; $u check 2>/dev/null; ok "offline is said so" '[ "$(J "s[\"trouble\"]")" = offline ] && [ "$(J "s[\"kind\"]" /run/argonix-update)" = offline ]'; ip link set $n up; ip route add default via 10.0.2.2
    flock /run/argonix-update.lock sleep 2 & sleep .5; $u check 2>/dev/null; r=$?; ok "one at a time" '[ $r = 3 ]'; wait $!
    $u check; r=$?; cp $S /out/check-$K.json; ok "it finds both" '[ $r = 0 ] && [ "$(J "sorted(p[\"name\"] for p in s[\"packages\"])")" = "['"'google-chrome', 'nano'"']" ]'
    ok "looking changed nothing" 'pacman -Q nano | grep -q " 1.0-1" && [ ! -e /var/lib/pacman/sync/core.db ]'
    # a package that takes away a library the desktop needs
    t0=$(date +%s%N); $u install; r=$?; echo "$K install: $(( ($(date +%s%N) - t0) / 1000000 )) ms"; cp $S /out/install-$K.json; cp /var/lib/argonix/update/install.log /out/install-$K.log
    ok "it installs both" '[ $r = 0 ] && ! pacman -Q nano google-chrome | grep -q " 1.0-1" && [ "$(J "s[\"packages\"]")" = "[]" ]'
    ok "Chrome's helper has its right" '[ "$(stat -c %a:%u /opt/google/chrome/chrome-sandbox)" = 4755:0 ]'; ok "all its files are as in the package" 'pacman -Qkk google-chrome > /out/qkk-$K 2>&1; ! grep -E "SHA256|Size|Symlink|Type|Permissions|missing" /out/qkk-$K'
    ok "nothing is left of the making" '[ ! -e /var/lib/argonix/update/browsers ] && [ ! -e /var/lib/pacman/sync/browsers.db ] && ! ls /var/lib/argonix/update | grep -q tmp'
    $u browser remove chrome; r=$?; ok "Chrome goes" '[ $r = 0 ] && ! pacman -Q google-chrome 2>/dev/null && [ ! -e /opt/google/chrome/chrome ]'
    echo firefox > /etc/argonix/browser-wanted; $u browser wanted; r=$?; ok "Firefox comes when it was wanted" '[ $r = 0 ] && pacman -Q firefox-mozilla && [ ! -e /etc/argonix/browser-wanted ] && grep -qx /usr/share/applications/firefox.desktop /etc/argonix/dock && grep -q http=firefox.desktop /etc/xdg/mimeapps.list'
    cp /etc/xdg/mimeapps.list /out/mime-$K; $u browser remove firefox; ok "and goes" '! pacman -Q firefox-mozilla 2>/dev/null && ! grep -q firefox /etc/xdg/mimeapps.list'
    $u browser add opera 2>/dev/null; ok "no other" '[ $? = 2 ]'
}
[ $P != old ] || { K=old B=$OLD O=$NEW; update; }
[ $P != new ] || { K=new B=$NEW O=$OLD; update; }
if [ $P = auto ]; then # updates that install themselves
    K=auto; older; install -m755 $NEW/argonix-update $OLD/argonix-update; u=$OLD/argonix-update A=/var/lib/argonix/update/auto H=/etc/pacman.d/hooks
    hook() { printf '[Trigger]\nOperation = Upgrade\nType = Package\nTarget = nano\n[Action]\nWhen = PostTransaction\nExec = /usr/bin/bash /run/last-step\n' > $H/zz-last.hook; echo "$1" > /run/last-step; }
    looked() { for i in $(seq 300); do sleep .2; systemctl is-active argonix-update.service | grep -q activ || break; done; }
    mkdir -p /run/ps/BAT0; echo Battery > /run/ps/BAT0/type; echo Discharging > /run/ps/BAT0/status; mount --bind /run/ps /sys/class/power_supply
    $u auto on; sleep 1; looked; ok "on battery it finds and waits" '[ -e $A ] && [ "$(J "s[\"held\"]")" = battery ] && pacman -Q nano | grep -q " 1.0-1" && ! systemctl -q is-active argonix-update-install'
    umount /sys/class/power_supply; hook 'touch /run/mid; sleep 6; touch /run/whole'; systemctl start argonix-update.service
    for i in $(seq 400); do [ -e /run/mid ] && break; sleep .2; done; systemctl show argonix-update-install -p Slice -p Nice -p KillMode | tr '\n' ' '; t0=$SECONDS; systemctl stop argonix-update-install
    ok "plugged in it installs, and a shutdown in the middle waits for it" '[ -e /run/whole ] && [ $((SECONDS - t0)) -ge 4 ] && ! pacman -Q nano google-chrome | grep -q " 1.0-1" && [ "$(J "s[\"packages\"]")" = "[]" ] && [ "$(J "s[\"installed\"] > 0")" = True ]'
    ok "no lock is left" '[ ! -e /var/lib/pacman/db.lck ]'
    d=$(ls -d /var/lib/pacman/local/nano-[0-9]*); v=${d##*/nano-}; sed -i "s/^$v\$/1.0-1/" $d/desc; mv $d /var/lib/pacman/local/nano-1.0-1; hook 'exit 1'; systemctl start argonix-update.service
    for i in $(seq 200); do sleep .2; [ "$(J 's.get("trouble")')" = hook ] && break; done; ok "a failed last step is said" '[ "$(J "s[\"trouble\"]")" = hook ]'
    sleep 1; systemctl start argonix-update.service; ok "and stays said after the next look" '[ "$(J "s[\"trouble\"]")" = hook ]'
    $u auto off; ok "off" '[ ! -e $A ]'; $u auto maybe 2>/dev/null; ok "nothing else" '[ $? = 2 ]'; echo done; exit
fi
[ $P = unit ] || { echo done; exit; }
# the new one where the old one was: by its unit, which shuts it in, and in the background
K=unit; older; install -m755 $NEW/argonix-update $OLD/argonix-update; ls /usr/lib/systemd/system/argonix-update.service && systemctl start argonix-update.service; ok "it looks, shut in by systemd" '[ "$(J "len(s[\"packages\"])")" = 2 ]'; systemctl status argonix-update.service --no-pager | tail -4
argonix_start=$($OLD/argonix-update start; echo $?); for i in $(seq 100); do sleep 1; [ "$(J 's["step"]' /run/argonix-update 2>/dev/null)" = done ] && ! systemctl -q is-active argonix-update-install && break; done; ok "it installs in the background" '[ $argonix_start = 0 ] && ! pacman -Q nano google-chrome | grep -q " 1.0-1"'
# a system that never looked for updates has no lists, and Firefox needs more than there is
K=new; older; rm -rf /var/lib/pacman/sync; $NEW/argonix-update browser add firefox; r=$?; ok "Firefox comes to a new system" '[ $r = 0 ] && pacman -Q firefox-mozilla ffmpeg'
echo done
