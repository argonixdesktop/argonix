#!/bin/bash
# run.sh OUTDIR [PROGRAM]: argonix-disks erases, divides, resizes and repairs drives in VMs. The drives are empty files made here, no real one is in a VM
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); p=$(realpath "${2:-$top/build/stage/bin/argonix-disks}")
mkdir -p "$top/build/run"; w=$(mktemp -d -p "$top/build/run"); trap 'rm -rf "${w:?}"' EXIT; cp "$p" "$w/argonix-disks"
for n in one two three; do
    mkdir "$w/$n"; echo $n > "$w/$n/part"; truncate -s 3G "$w/$n/a.raw"; truncate -s 2G "$w/$n/b.raw"; truncate -s 1G "$w/$n/c.raw"
    timeout 300 python3 "$top/tests/vm/run.py" "$o-$n" --systemd --file "$t/root.sh" --file "$w/argonix-disks" --file "$w/$n/part" --inner "$w/$n/a.raw" --inner "$w/$n/b.raw" --inner "$w/$n/c.raw" done:240 > "$w/$n/said" 2>&1 &
done; wait
bad=0
for n in one two three; do cat "$o-$n/root.log"; if grep -q '^FAIL' "$o-$n/root.log" || ! grep -q '^done' "$o-$n/root.log"; then bad=1; fi; done
exit $bad
