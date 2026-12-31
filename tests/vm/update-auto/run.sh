#!/bin/bash
# run.sh OUTDIR: the message and the switch, in two VMs. OUTDIR-message: shown, stays, asked. OUTDIR-page: page, hook. The installs are in tests/vm/rust, PARTS=auto
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
one() { mkdir "$w/$1"; echo $1 > "$w/$1/part"; p=$1; shift; timeout 110 python3 "$top/tests/vm/run.py" "$o-$p" --gl --systemd --file "$t/root.sh" --file "$w/$p/part" "$@" > "$w/$p/said" 2>&1; }
one message until:shown shot:shown until:stays click:1857,${Y:-106} until:asked shot:asked & one page until:page shot:page until:hook shot:hook done:60 & wait
cat "$w"/*/said "$o-message/root.log" "$o-page/root.log"; ! grep -q FAIL "$o-message/root.log" "$o-page/root.log"
