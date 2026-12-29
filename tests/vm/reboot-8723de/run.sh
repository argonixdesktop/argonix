#!/bin/bash
# run.sh OUTDIR: the drivers of a Wi-Fi chip that a restart leaves stuck are taken out at the very end of it
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
timeout 100 python3 "$top/tests/vm/run.py" "$o" --systemd --size 1280x800 --file "$t/root.sh" --file "$top/build/src/linux/power/argonix-8723de.shutdown" done:40 wait:18 2> /dev/null     # it ends with the VM, which does not start again
grep PASS "$o/root.log"; grep FAIL "$o/root.log"
for m in btusb rtw88_8723de; do grep -aqs "RTL8723DE, $m is out" "$o"/*.log && echo "PASS: $m is out" || echo "FAIL: $m is out"; done
