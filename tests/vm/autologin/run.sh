#!/bin/bash
# run.sh OUTDIR: automatic login with a real greetd
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 110 python3 "$top/tests/vm/run.py" "$o" --login --gl --file "$t/root.sh" --file "$top/linux/login/argonix-autologin.pam" until:in shot:desktop done:60
cat "$o/root.log"; grep -q '^done' "$o/root.log" && ! grep -q '^FAIL' "$o/root.log"
