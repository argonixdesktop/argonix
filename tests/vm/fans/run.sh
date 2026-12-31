#!/bin/bash
# run.sh OUTDIR: fans set in Settings, up to the files of the kernel
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 110 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$top/linux/fans/argonix-fans.service" --file "$top/linux/fans/org.argonix.policy" until:ready click:846,1042 wait:3 shot:page click:1290,580 wait:.6 shot:menu click:1290,602 wait:2 shot:manual drag:1196,621,1285,621 wait:2 shot:slid click:1290,751 wait:.6 click:1290,795 wait:2 shot:curve drag:1364,400,1364,640 wait:1 shot:more done:${WAIT:-40}
cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
