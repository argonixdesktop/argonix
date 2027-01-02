#!/bin/bash
# run.sh OUTDIR: copies, pastes and saves in Text Editor with Control, then with Command. Half a minute
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
way() { echo "key:$1+a wait:.2 key:$1+c wait:.2 key:end wait:.1 key:$1+v wait:.4 key:$1+s wait:1 touch:look$2 until:looked$2"; }
timeout 90 python3 "$top/tests/vm/run.py" "$o" --systemd --size 1280x800 --file "$t/root.sh" until:up $(way ctrl 1) $(way meta_l 2) shot:end done:10 > "$o.log" 2>&1
bad=0; check() { if [ "$(grep -cx abcdef "$o/$2.txt" 2> /dev/null)" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1"; bad=1; fi; }
check 'Control copies, pastes and saves' 1 2; check 'Command does' 2 4; exit $bad
