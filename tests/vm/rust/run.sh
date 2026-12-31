#!/bin/bash
# run.sh OUTDIR: argonix-disk and argonix-update with everything they do as root, in VMs with the internet. Compares them with what this computer has installed
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
mkdir -p "$top/build/run"; w=$(mktemp -d -p "$top/build/run"); trap 'rm -rf "$w"' EXIT     # not /tmp, the VM has one of its own instead
tar -C /var/lib/pacman -cf "$w/local.tar" local; cp /etc/pacman.conf "$w/"
for p in ${PARTS:-disk old new unit auto}; do
    mkdir "$w/$p"; echo $p > "$w/$p/part"; truncate -s 12G "$w/$p/var.img"
    timeout 300 python3 "$top/tests/vm/run.py" "$o-$p" --systemd --net --plain --inner "$w/$p/var.img" --file "$t/root.sh" --file "$w/$p/part" --file "$w/local.tar" --file "$w/pacman.conf" done:240 > "$w/$p/said" 2>&1 &
done; wait
for p in ${PARTS:-disk old new unit auto}; do cat "$w/$p/said" "$o-$p/root.log"; done
[[ " ${PARTS:-old new} " = *" old "* ]] || exit 0
# the same was found and written down, but for the times
for f in check install; do
    for k in old new; do python3 -c 'import json,sys; s=json.load(open(sys.argv[1])); print(json.dumps({a: "T" if a in ("checked", "installed") else {**b, "time": "T", "boot": "B"} if a == "after" and b else b for a, b in s.items()}, sort_keys=True))' "$o-$k/$f-$k.json" > "$w/said-$k"; done
    cmp "$w/said-old" "$w/said-new" && echo "PASS both: $f says the same" || { echo "FAIL both: $f"; cat "$w/said-old" "$w/said-new"; }
done
cmp "$o-old/mime-old" "$o-new/mime-new" && echo "PASS both: the same opens links"
