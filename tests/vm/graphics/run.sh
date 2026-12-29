#!/bin/bash
# run.sh OUTDIR: the desktop goes to the card with the display, and the switch for laptops with two GPUs with its way back
t=$(cd "$(dirname "$0")" && pwd); r=$t/../run.py; o=$(realpath -m "$1")
timeout 90 python3 "$r" "$o/card" --systemd --gpus 2 --size 1280x800 --file "$t/card/root.sh" done:70 &
timeout 100 python3 "$r" "$o/switch" --login --size 1280x800 --file "$t/switch/root.sh" wait:14 shot:login type:first-pass key:ret wait:8 shot:in done:55 shot:end & wait
cat "$o"/{card,switch}/root.log
