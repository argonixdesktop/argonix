#!/bin/bash
# run.sh OUTDIR: drives built in, plugged in, taken off and plugged in while locked. Makes its own small drives
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); w=$(mktemp -d -p "$(dirname "$o")"); trap 'rm -r "${w:?}"' EXIT
cd "$w" || exit; PATH=$PATH:/usr/sbin
truncate -s 300M stick.raw efi.raw win.raw; printf 'label: dos\nstart=2048,size=520000,type=7\nstart=522048,size=65536,type=ef\n' | sfdisk -q stick.raw
truncate -s $((520000 * 512)) a; mkfs.exfat -q -L 'My Stick' a; truncate -s 32M b; mkfs.vfat -n VTOYEFI b > /dev/null
dd if=a of=stick.raw bs=512 seek=2048 conv=notrunc,sparse status=none; dd if=b of=stick.raw bs=512 seek=522048 conv=notrunc,sparse status=none
mkdir t; echo hello > t/hello.txt; truncate -s 400M games.raw; mkfs.ext4 -q -L Games -d t -E root_owner=1000:1000 games.raw
printf 'label: gpt\nsize=100M,type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B\n' | sfdisk -q efi.raw; truncate -s 100M e; mkfs.vfat -n ESP e > /dev/null
dd if=e of=efi.raw bs=512 seek=2048 conv=notrunc,sparse status=none; "$top/scripts/env.sh" mkfs.ntfs -Q -F -q win.raw > /dev/null 2>&1
timeout 400 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --inner games.raw --inner efi.raw --inner win.raw \
    until:1 plug:stick.raw until:2 click:740,1043 wait:3 shot:window click:793,641 wait:2 shot:ejected until:3 unplug:stick.raw \
    until:4 plug:stick.raw until:5 unplug:stick.raw until:6 plug:stick.raw done:30 shot:end
cat "$o/root.log"
