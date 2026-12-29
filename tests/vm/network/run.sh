#!/bin/bash
# run.sh OUTDIR: Finder and argonix-share with a pretend NAS
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 400 python3 "$top/tests/vm/run.py" "$o" --gl --systemd --file "$t/root.sh" --file "$t/nas.sh" --file "$top/build/src/linux/fans/org.argonix.policy" \
    until:2 click:740,1043 wait:4 shot:window click:710,543 wait:3 shot:which click:1000,410 wait:1 key:down wait:.3 key:ret wait:3 shot:login \
    type:ann key:tab type:an,pass key:ret wait:4 shot:private click:793,543 wait:3 shot:ejected key:meta_l+k wait:1.5 type:mynas.local/Movies shot:server key:ret wait:4 shot:movies wait:1 shot:ui done:20
cat "$o/root.log"
