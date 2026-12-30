#!/bin/bash
# run.sh OUTDIR: Screenshot on two displays: an area copied, a display saved, films with sound that are stopped in the menu bar and by starting it again.
# wf-recorder comes from pacman's cache, or from the folder in REC_PACKAGES
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
p=$(ls "${REC_PACKAGES:-/var/cache/pacman/pkg}"/wf-recorder-[0-9]*.pkg.tar.zst 2> /dev/null | tail -1); [ -r "$p" ] || { echo "the package of wf-recorder is not there"; exit 1; }
timeout 118 python3 "$top/tests/vm/run.py" "$o" --gl --outputs 2 --systemd --file "$t/root.sh" --file "$p" until:ready drag:300,300,900,700 wait:.6 shot:area click:506,738 wait:1.5 shot:copied \
    until:second wait:.5 click:878,954 wait:.5 shot:choose click:2500,200 wait:.5 shot:chosen click:2754,360 wait:1.5 shot:saved \
    until:third wait:.3 click:1020,954 wait:.4 drag:300,300,900,700 wait:.5 click:682,738 wait:3 shot:film until:stop shot:bar click:1640,12 wait:2 shot:stopped \
    until:fourth wait:.3 drag:300,300,900,700 wait:.5 click:682,738 wait:2 shot:again done:30 > "$o.log" 2>&1
grep '^PASS\|^FAIL' "$o/root.log"; ! grep -q '^FAIL' "$o/root.log" && grep -q '^done' "$o/root.log"
