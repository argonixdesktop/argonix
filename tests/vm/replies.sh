#!/bin/bash
# Fifteen (COUNT) replies to notifications in a row, each typed right after the click: every one has to reach the program, none the
# window below. replies.sh OUTDIR, ARGON_STAGE=/usr/lib/argonix for the installed version
v=$(cd "$(dirname "$0")" && pwd); steps=() n=${COUNT:-15}
for i in $(seq $n); do steps+=(wait:${GAP:-1.6} move:1700,60 wait:.35 click:1860,78 wait:.3 type:hello key:ret wait:.55); done
timeout 400 python3 "$v/run.py" "$1" --gl --env SWC_INPUT_TRACE=1 ${PERTURB:+--env "MALLOC_PERTURB_=$PERTURB"} ${PREPARE:+--file "$PREPARE"} --sh "$(cat <<'G' | sed "s/COUNT/$n/g"
[ -e /out/.argon-vm ] || exit 1
exec > /out/result 2>&1
busctl --user --json=short --match "type='signal',interface='org.freedesktop.Notifications'" monitor > /tmp/signals 2>/dev/null & sleep .5
for i in $(seq COUNT); do
	n=$(grep -c NotificationReplied /tmp/signals)
	busctl --user call org.freedesktop.Notifications /org/freedesktop/Notifications org.freedesktop.Notifications Notify 'susssasa{sv}i' Chat 0 '' "Anna $i" 'Are you there?' 2 inline-reply Reply 0 -- -1 > /dev/null
	for k in $(seq 60); do [ "$(grep -c NotificationReplied /tmp/signals)" -gt "$n" ] && break; sleep .05; done
done
n=$(grep NotificationReplied /tmp/signals | grep -c '"hello"'); [ "$n" = COUNT ] && echo "PASS: all COUNT replies arrive" || echo "FAIL: $n of COUNT replies arrive"
echo done
G
)" wait:${START:-16} 'type:sh /out/t.sh\n' "${steps[@]}" wait:1 shot:end > /dev/null; cat "$1/result"
