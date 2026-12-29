#!/bin/bash
# A Ventoy stick with an image on it, as a file that tests/vm/run.py --iso can start.
# usage: ventoy.sh VENTOY-FOLDER IMAGE.iso OUT.img   (the unpacked ventoy-*-linux.tar.gz)
set -euo pipefail
v=$1 iso=$2 out=$3; part2=65536 # sectors
size=$(( ($(stat -c %s "$iso") / 1048576 + 128) * 2048 )); start2=$((2048 + size))
rm -f "$out"; truncate -s $(((start2 + part2) * 512)) "$out"
printf 'label: dos\nstart=2048, size=%s, type=c, bootable\nstart=%s, size=%s, type=ef\n' $size $start2 $part2 | sfdisk -q "$out"
dd status=none conv=notrunc if="$v/boot/boot.img" of="$out" bs=1 count=446
xzcat "$v/boot/core.img.xz" | dd status=none conv=notrunc iflag=fullblock of="$out" bs=512 count=2047 seek=1
xzcat "$v/ventoy/ventoy.disk.img.xz" | dd status=none conv=notrunc iflag=fullblock of="$out" bs=512 count=$part2 seek=$start2
head -c 16 /dev/urandom | dd status=none conv=notrunc of="$out" seek=384 bs=1
head -c 4 /dev/urandom | dd status=none conv=notrunc of="$out" seek=440 bs=1
mkfs.vfat -F 32 -n Ventoy --offset 2048 "$out" $((size / 2)) > /dev/null
MTOOLS_SKIP_CHECK=1 mcopy -i "$out@@1M" "$iso" ::
