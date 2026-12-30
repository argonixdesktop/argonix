# argonix-disks makes images of drives and restores them, on the VM's own empty drives. Runs as root, see run.sh
b=/argon/bin; D=$b/argonix-disks; mkdir -p /tmp/s; for p in /out/*.pkg.tar.zst; do bsdtar -xf $p -C /tmp/s; done; cp -an /tmp/s/usr/. /usr/; ldconfig 2> /dev/null
ok() { if eval "$2"; then echo "PASS: $1 ($SECONDS s)"; else echo "FAIL: $1 ($SECONDS s): $(tail -c 300 /tmp/why)"; fi; }
# they stop when standard input ends, as with the window that started them
d() { "$D" "$@" 2> /tmp/why > /tmp/said < <(exec sleep 600); }
settle() { udevadm settle; sleep .5; }; at() { findmnt -nro TARGET "/dev/$1" | head -1 | sed 's/\\x20/ /g'; }
modprobe loop; systemctl start udisks2; for i in $(seq 50); do "$D" list > /dev/null 2>&1 && break; sleep .2; done
by() { lsblk -dbnro NAME,SIZE | awk -v s=$(($1 << 30)) '$2 == s {print $1; exit}'; }
A=$(by 3) B=$(by 2) C=$(by 1); echo "drives: $A $B $C"; mkdir -p /tmp/im; mount -t tmpfs -o size=6G none /tmp/im
one() {
d erase $C ext4 Holiday gpt; settle; p=$(lsblk -nrpo NAME /dev/$C | sed -n 2p); p=${p#/dev/}; d mount $p; m=$(at $p); mkdir -p "$m/A folder/ü"; head -c 40M /dev/urandom > "$m/A folder/ü/a rather long name of a file, with more than sixty-four letters in it.bin"; s=$(cd "$m/A folder"; sha256sum */*)
d image $p /tmp/im/files.iso files; r=$?; mkdir -p /tmp/iso; ok "the files of a volume become a disc" '[ $r = 0 ] && file /tmp/im/files.iso | grep -q "ISO 9660.*Holiday" && mount -o loop,ro /tmp/im/files.iso /tmp/iso && [ "$(cd "/tmp/iso/A folder"; sha256sum */*)" = "$s" ] && [ ! -e /tmp/iso/lost+found ]'
umount /tmp/iso; ok "with names Windows reads" 'mount -o loop,ro,norock /tmp/im/files.iso /tmp/iso && ls "/tmp/iso/A folder/ü" | grep -q "^a rather long name"'; umount /tmp/iso
ok "it says how far it is" 'grep -qE "^read [0-9]+ 10000$" /tmp/said'
d image $C /tmp/im/all.img exact; r=$?; settle; ok "a whole drive becomes an image" '[ $r = 0 ] && [ $(stat -c %s /tmp/im/all.img) = $((1 << 30)) ] && [ $(stat -c %a /tmp/im/all.img) = 600 ]'
ok "what is empty takes no room" '[ $(du -m /tmp/im/all.img | cut -f1) -lt 200 ]'
ok "and it is mounted again" '[ -n "$(at $p)" ]'
d erase $B vfat OTHER dos; settle; d restore /tmp/im/all.img $B; r=$?; settle; q=$(lsblk -nrpo NAME /dev/$B | sed -n 2p); q=${q#/dev/}
ok "restored to a larger drive" '[ $r = 0 ] && grep -q "^check " /tmp/said && d mount $q && [ "$(cd "$(at $q)/A folder"; sha256sum */*)" = "$s" ]'
d image $p /tmp/im/part.img exact; r=$?; ok "one volume becomes an image" '[ $r = 0 ]'
d erase $p vfat GONE; settle; d restore /tmp/im/part.img $p; r=$?; settle; ok "and comes back" '[ $r = 0 ] && d mount $p && [ "$(cd "$(at $p)/A folder"; sha256sum */*)" = "$s" ]'
}
two() {
# a disc that starts a computer: with a partition map and a part behind its files
mkdir -p /tmp/f; head -c 20M /dev/urandom > /tmp/f/x; head -c 5M /dev/urandom > /tmp/efi.img; xorriso -as mkisofs -quiet -V START -o /tmp/im/start.iso -append_partition 2 0xef /tmp/efi.img /tmp/f 2> /dev/null; ls -l /tmp/im/start.iso
d erase $B btrfs Old gpt; settle; d restore /tmp/im/start.iso $B; r=$?; settle; ok "an .iso onto a drive" '[ $r = 0 ] && cmp -n $(stat -c %s /tmp/im/start.iso) /tmp/im/start.iso /dev/$B && blkid -p /dev/$B | grep -q START'
ok "nothing of the old map is left" '! lsblk -nro LABEL /dev/$B | grep -q Old && ! tail -c 1M /dev/$B | grep -q "EFI PART"'
d image $B /tmp/im/again.iso disc; r=$?; ok "and back into an .iso, all of it" '[ $r = 0 ] && n=$(stat -c %s /tmp/im/again.iso) && cmp -n $n /tmp/im/start.iso /tmp/im/again.iso && [ $(tail -c +$((n + 1)) /tmp/im/start.iso | tr -d "\\0" | wc -c) = 0 ] && [ $n -gt 26000000 ]'
d open /tmp/im/start.iso; r=$?; l=$(cat /tmp/said); ok "an image opens as a drive" '[ $r = 0 ] && cmp "$(lsblk -nro MOUNTPOINT /dev/$l | grep /START)/x" /tmp/f/x && [ "$(cat /sys/class/block/$l/ro)" = 1 ]'
d open /tmp/im/start.iso; ok "once, not twice" '[ "$(cat /tmp/said)" = "$l" ]'; ok "and is ejected" 'd eject $l && ! losetup -a | grep -q start.iso'
}
three() {
d erase $A btrfs Keep gpt; settle; p=$(lsblk -nrpo NAME /dev/$A | sed -n 2p); p=${p#/dev/}; d mount $p; m=$(at $p); echo here > $m/file; truncate -s 100M $m/on.img; echo x >> $m/on.img; echo x > /tmp/im/small.img; truncate -s 5G /tmp/im/large.img
here() { [ -n "$(at $p)" ] || d mount $p; [ "$(cat "$(at $p)/file")" = here ]; }
ok "not from the drive it goes to" '! d restore $m/on.img $A && grep -q "on this drive" /tmp/why && here'
ok "not onto the drive it is made of" '! d image $A $m/self.img exact && grep -q "drive it is made of" /tmp/why && here && ! ls $m | grep self'
ok "not when it is larger" '! d restore /tmp/im/large.img $A && grep -q "needs 5.4 GB" /tmp/why && here'
gzip -c /tmp/im/small.img > /tmp/im/packed.img; ok "not when it is compressed" '! d restore /tmp/im/packed.img $A && grep -q compressed /tmp/why && here'
mkdir -p /run/argonix-top; mount /dev/$p /run/argonix-top; ok "not over the running system" '! d restore /tmp/im/small.img $A && grep -q "running from it" /tmp/why && ! d image $A /tmp/im/no.img exact && grep -q "running from it" /tmp/why && here'; umount /run/argonix-top
sleep 300 < $m/file & ok "not while it is in use" '! d restore /tmp/im/small.img $A && [ "$(cat $m/file)" = here ]'; kill %1
ok "the part with rights refuses a mounted drive by itself" 'd mount $p; ! $b/argonix-image write $A < /tmp/im/small.img 2> /tmp/why && grep -q "in use" /tmp/why && here'
ok "and a name that is no drive" '! $b/argonix-image write ../tmp/im/small.img < /tmp/im/small.img 2> /tmp/why && ! $b/argonix-image write null < /tmp/im/small.img 2> /tmp/why'
ok "a person cannot run it" '! runuser -u tester -- $b/argonix-image read $A all > /tmp/im/t 2> /tmp/why && grep -q administrator /tmp/why'
# stopped in the middle: the window closes the pipe
mkfifo /tmp/pipe; head -c 200M /dev/urandom > /tmp/im/r.img; truncate -s 1900M /tmp/im/r.img; "$D" restore /tmp/im/r.img $B < /tmp/pipe > /tmp/said 2> /tmp/why & w=$!; exec 9> /tmp/pipe; for i in $(seq 100); do grep -q '^write [1-9]' /tmp/said && break; sleep .02; done; exec 9>&-; wait $w; r=$?; sleep 1; echo "ended with $r: $(tail -n 1 /tmp/said)"; pgrep -af argonix-image
ok "it stops when the window goes" '[ $r = 130 ] && ! pgrep -f argonix-image > /dev/null'
"$D" image $B /tmp/im/half.img exact < /tmp/pipe > /tmp/said 2> /tmp/why & w=$!; exec 9> /tmp/pipe; for i in $(seq 100); do grep -q '^read [1-9]' /tmp/said && break; sleep .02; done; exec 9>&-; wait $w; sleep 1; ok "half an image is no image" '! ls /tmp/im | grep half'
mkdir -p /tmp/full; mount -t tmpfs -o size=50M none /tmp/full; ok "a full disk is told" '! d image $B /tmp/full/a.img exact && grep -q "not enough room" /tmp/why && [ -z "$(ls /tmp/full)" ]'
}
$(cat /out/part)
echo done
