#!/bin/bash
# run.sh OUTDIR: Launchpad is arranged by dragging, one on another makes a folder, a click opens it, Escape and a started program close it, and the Dock is gone meanwhile
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 118 python3 "$top/tests/vm/run.py" "$o" --systemd --file "$t/root.sh" until:ready click:684,1042 wait:1.5 shot:open \
    down:510,198 glide:510,198,860,200 wait:.7 shot:dragging up: wait:.8 shot:moved \
    down:285,373 glide:285,373,510,373 wait:.8 shot:into up: wait:.8 type:Feet key:ret wait:.6 shot:folder \
    key:esc wait:.6 shot:named click:285,373 wait:.7 shot:reopened down:733,570 glide:733,570,733,900 wait:.9 up: wait:.6 shot:out \
    down:510,198 glide:510,198,350,300 wait:.3 glide:350,300,325,350 wait:.1 glide:325,350,290,373 wait:.15 up: wait:.8 shot:fed \
    rclick:1500,960 wait:.8 shot:menu key:esc wait:.5 key:esc wait:.8 shot:closed click:684,1042 wait:1 shot:again click:734,198 wait:3 shot:opened done:10
cat "$o/root.log"; ! grep -q FAIL "$o/root.log" && grep -q '^done' "$o/root.log"
