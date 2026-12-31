#!/bin/bash
# run.sh OUTDIR: the search for a board's fan chip
t=$(cd "$(dirname "$0")" && pwd); o=$(realpath -m "$1")
timeout 60 python3 "$t/../run.py" "$o" --gl --systemd --file "$t/root.sh" done:20; cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
