#!/bin/bash
# run.sh OUTDIR: an update can be installed while the one before waits for a log out
t=$(cd "$(dirname "$0")" && pwd); o=$(realpath -m "$1")
timeout 110 python3 "$t/../run.py" "$o" --gl --systemd --file "$t/root.sh" until:waits shot:waits until:next shot:next click:18,13 wait:1 shot:menu key:esc done:70
cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
