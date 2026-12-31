#!/bin/bash
# run.sh OUTDIR: fans set in Settings, up to the files of the kernel
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 110 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$t/hardware.sh" --file "$top/linux/fans/argonix-fans.service" --file "$top/linux/fans/org.argonix.policy" until:ready click:846,1042 wait:3 click:616,256 wait:1.5 shot:page click:1352,476 wait:.6 shot:menu click:1352,498 wait:2 shot:manual drag:1258,561,1347,561 wait:2 shot:slid click:1352,690 wait:.6 click:1352,734 wait:2 shot:curve click:1360,146 wait:1 type:Loud wait:.5 shot:sheet key:ret wait:2 click:1382,188 wait:1 shot:more done:${WAIT:-40}
cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
