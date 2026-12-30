# argonix-disks with everything it does, on the VM's own empty drives. Runs as root, see run.sh
D=/tmp/argonix-disks; cp /out/argonix-disks $D; chmod 755 $D
ok() { if eval "$2"; then echo "PASS: $1 ($SECONDS s)"; else echo "FAIL: $1 ($SECONDS s): $(tail -c 300 /tmp/why)"; fi; }
d() { "$D" "$@" 2> /tmp/why; }
J() { "$D" list | python3 -c "import json,sys; l=json.load(sys.stdin); d={x['device']:x for x in l}; v={y['device']:y for x in l for y in x['volumes']}; print($1)"; }
part() { lsblk -nrpo NAME "/dev/$1" | sed -n "$(($2 + 1))p" | sed 's|/dev/||'; }
settle() { udevadm settle; sleep .5; }
systemctl start udisks2; for i in $(seq 50); do "$D" list > /dev/null 2>&1 && break; sleep .2; done
by() { lsblk -dbnro NAME,SIZE | awk -v s=$(($1 << 30)) '$2 == s {print $1; exit}'; }
A=$(by 3) B=$(by 2) C=$(by 1); lsblk; echo "drives: $A $B $C"; [ -n "$A" ] && [ -n "$B" ] && [ -n "$C" ] || { echo "FAIL: no drives"; echo done; exit; }
one() {
ok "an empty drive is listed" '[ "$(J "d[\"$A\"][\"volumes\"]")" = "[]" ]'
for f in btrfs ext4 exfat vfat ntfs; do
    d erase $B $f "My $f" gpt; r=$?; settle; p=$(part $B 1)
    ok "a whole drive becomes $f" '[ $r = 0 ] && [ "$(J "v[\"$p\"][\"format\"]")" = $f ] && [ "$(J "v[\"$p\"][\"label\"].lower()")" = "my $f" ]'
    d mount $p; r=$?; m=$(findmnt -nro TARGET /dev/$p | head -1 | sed 's/\\x20/ /g'); ok "$f is mounted and takes a file" '[ $r = 0 ] && echo hello > "$m/file" && [ "$(cat "$m/file")" = hello ]'
    ok "a mounted $f is checked and mounted again" '[ "$(d check $p)" = good ] && findmnt /dev/$p > /dev/null'
    ok "$f is repaired, its file stays" '[ "$(d repair $p)" = good ] && m=$(findmnt -nro TARGET /dev/$p | head -1 | sed "s/\\\\x20/ /g") && [ "$(cat "$m/file")" = hello ]'
    d erase $p $f second; r=$?; settle; ok "one volume is erased while mounted ($f)" '[ $r = 0 ] && [ "$(J "v[\"$p\"][\"label\"].lower()")" = second ]'
done
d erase $C vfat STICK dos; r=$?; settle; ok "a drive with the older map" '[ $r = 0 ] && [ "$(J "d[\"$C\"][\"table\"]")" = dos ] && [ "$(J "v[\"$(part $C 1)\"][\"label\"]")" = STICK ]'
}
two() {
# several on one drive
d erase $A btrfs One gpt; settle; p=$(part $A 1); G=$((1 << 30))
for f in btrfs ext4 ntfs; do
    d erase $p $f Keep; settle; d mount $p; m=$(findmnt -nro TARGET /dev/$p | head -1); head -c 50M /dev/urandom > $m/big; s=$(sha256sum < $m/big)
    same() { d mount $p; m=$(findmnt -nro TARGET /dev/$p | head -1); [ "$(sha256sum < $m/big)" = "$s" ]; }
    d resize $p $G; r=$?; settle; ok "$f gets smaller, its file stays" '[ $r = 0 ] && [ $(lsblk -bdnro SIZE /dev/$p) -le $((G + 4194304)) ] && same && [ "$(d check $p)" = good ]'
    ok "$f has free space behind it" '[ "$(J "len(d[\"$A\"][\"free\"])")" = 1 ]'
    d resize $p $((2 * G)); r=$?; settle; ok "$f gets larger, its file stays" '[ $r = 0 ] && [ $(df -B1 --output=size $(findmnt -nro TARGET /dev/$p | head -1) | tail -1) -gt $((18 * G / 10)) ] && same && [ "$(d check $p)" = good ]'
    d resize $p $((3 * G - 2097152)); settle
done
d resize $p $G; settle; o=$(J "d['$A']['free'][0]['offset']"); n=$(J "d['$A']['free'][0]['size']")
d add $A $o $((n / 2)) ext4 Two; r=$?; settle; q=$(part $A 2); ok "a volume is added" '[ $r = 0 ] && [ "$(J "v[\"$q\"][\"label\"]")" = Two ] && same'
ok "not where one is" '! d add $A $o $((n / 2)) ext4 Three && grep -q "not free" /tmp/why'
ok "one grows only into free space" '! d resize $p $((2 * G)) && grep -q "free space" /tmp/why && same'
d delete $q; r=$?; settle; ok "a volume is deleted, the other stays" '[ $r = 0 ] && ! [ -b /dev/$q ] && same'
}
three() {
# what must not happen
d erase $C vfat STICK dos; d erase $A btrfs One gpt; settle; p=$(part $A 1); G=$((1 << 30)); d mount $p; m=$(findmnt -nro TARGET /dev/$p | head -1); head -c 50M /dev/urandom > $m/big; s=$(sha256sum < $m/big)
mkdir -p /run/argonix-top; d unmount $p; mount /dev/$p /run/argonix-top
for c in "erase $A btrfs X gpt" "erase $p btrfs X" "delete $p" "unmount $A" "eject $A" "repair $p"; do ok "not the system: ${c%% *}" '! d $c && grep -q "running from it" /tmp/why && [ -s /run/argonix-top/big ]'; done
ok "the running system is checked in place" '[ "$(d check $p)" = good ] && findmnt /run/argonix-top > /dev/null'
umount /run/argonix-top; d mount $p; m=$(findmnt -nro TARGET /dev/$p | head -1)
sleep 300 < $m/big & ok "in use, it is not erased" '! d erase $p ext4 X && [ "$(sha256sum < $m/big)" = "$s" ]'; kill %1
ok "a name that does not fit changes nothing" '! d erase $C vfat "much too long a name" dos && [ "$(J "v[\"$(part $C 1)\"][\"label\"]")" = STICK ]'
ok "no such drive" '! d erase nothere ext4 X && grep -q "not there" /tmp/why'
# damage is found
d erase $B ext4 Hurt gpt; settle; q=$(part $B 1); d erase $q ext4 Hurt; settle; d unmount $q; debugfs -w -R 'clri <2>' /dev/$q > /dev/null 2>&1; ok "damage is found" '[ "$(d check $q)" = damaged ]'
ok "and repaired" '[ "$(d repair $q)" = good ] && [ "$(d check $q)" = good ]'
d erase $q btrfs Hurt; settle; d unmount $q; dd if=/dev/urandom of=/dev/$q bs=1M seek=20 count=200 conv=notrunc status=none; sync
ok "a damaged btrfs is found and left alone" '[ "$(d check $q)" != good ] && x=$(sha256sum < /dev/$q) && ! d repair $q > /dev/null && [ "$(sha256sum < /dev/$q)" = "$x" ]'
}
$(cat /out/part)
echo done
