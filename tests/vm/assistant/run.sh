#!/bin/bash
# run.sh OUTDIR [VOICE.tar | mic noisy.wav [VOICE.tar] | setup]: the assistant with a pretended AI. With VOICE.tar (the voice's files as got/ and spoken questions) it is spoken to
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); tmp=$(mktemp -d); trap 'rm -r "$tmp"' EXIT
one() { cp "$t/$1.sh" "$tmp/root.sh"; a=("$2" --gl --systemd --file "$t/lib.sh" --file "$t/ai.py" --file "$tmp/root.sh"); shift 2; timeout 170 python3 "$top/tests/vm/run.py" "${a[@]}" "$@"; }
if [ "$2" = mic ]; then one mic "$o" --processors ${N:-8} --file "$3" ${4:+--file "$4"} until:ready done:60
elif [ "$2" = setup ]; then echo "$STEPS" > "$tmp/steps"; one setup "$o" --net ${STEPS:+--file "$tmp/steps"} until:ready 'type:sh /tmp/s' key:ret ${STEPS:-until:shown click:1299,356 wait:.8 shot:choose click:1315,609 wait:.8 click:1300,336 wait:1 type:localhost:8099 key:ret wait:2.5 shot:connect click:1315,451 wait:.8 click:1300,336 wait:4 shot:tried click:1315,460 until:on wait:1 shot:voice click:1325,408 wait:1 shot:end} done:60
elif [ -n "$2" ]; then one voice "$o" --file "$2" until:ready 'type:sh /tmp/s' key:ret done:110
else one window "$o" until:ready 'type:sh /tmp/s' key:ret until:open1 click:1659,13 until:type1 wait:.3 'type:why is the sky blue' key:ret until:type2 wait:.3 'type:please delete the old file' key:ret \
    until:yes click:1825,180 until:type3 wait:.5 'type:run the command' key:ret until:no wait:.3 shot:cmd click:1762,225 until:type4 wait:.5 'type:set a timer' key:ret wait:3.5 'type:make it dark' key:ret \
    until:type5 click:1659,13 wait:1 'type:please write a long note to everybody about the party on friday that begins at seven and ends when the last guest is gone home' until:esc key:esc until:icon click:1659,13 until:esc2 key:esc done:60; fi
cat "$o/root.log"
