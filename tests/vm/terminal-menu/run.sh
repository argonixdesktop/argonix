#!/bin/bash
# run.sh OUTDIR: the menu of a right click in the Terminal copies a word and pastes it, and a program that reads the mouse gets the click itself. Half a minute
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1")
# from where the menu opens Copy is 19 down, Paste 41
timeout 100 python3 "$top/tests/vm/run.py" "$o" --systemd --size 1280x800 --file "$t/root.sh" --sh "stty raw -echo; printf '\033[?1000h'; dd bs=6 count=1 of=mouse.txt 2> /dev/null; printf '\033[?1000l'; stty sane" wait:12 \
    type:echo key:spc type:abcdef key:ret wait:.5 click:100,274 click:100,274 wait:.3 shot:word rclick:500,350 wait:.7 shot:menu click:520,369 wait:.5 \
    type:tee key:spc type:word.txt key:ret wait:.5 rclick:500,350 wait:.7 click:520,391 wait:.5 key:ret key:ctrl+d wait:.5 shot:pasted \
    type:sh key:spc type:/out/t.sh key:ret wait:1 rclick:500,350 wait:.7 shot:mouse wait:.3 touch:end done:20 > "$o.log" 2>&1
bad=0; check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: $2"; bad=1; fi; }
check 'Copy and Paste of the menu' "$(head -1 "$o/word.txt" 2> /dev/null)" abcdef
check 'a program that reads the mouse gets the right click' "$(head -c 4 "$o/mouse.txt" 2> /dev/null | od -An -tx1 | tr -d ' ')" 1b5b4d22
exit $bad
