#!/bin/bash
# run.sh OUTDIR: fan profiles, picked in Control Center
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 110 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$t/../fans/hardware.sh" --file "$top/linux/fans/argonix-fans.service" --file "$top/linux/fans/org.argonix.policy" until:ready click:1763,13 wait:1.5 shot:panel click:1830,190 wait:1 shot:menu click:1760,279 wait:2 shot:full click:1830,190 wait:1 shot:menu2 click:1760,${OWN:-312} wait:2 shot:own until:checked key:esc wait:.5 click:846,1042 wait:3 shot:settings done:${WAIT:-30}
cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
