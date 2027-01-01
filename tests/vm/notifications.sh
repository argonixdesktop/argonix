#!/bin/bash
# Notifications in VMs, three at a time: service (as programs see it), clicks (banners and the clock), more (replies, touchpad,
# sound, history), schedule, own (an Argon program's, and Settings' page). Name some to run only these.
# Pictures are left in build/run/notifications-NAME
top=$(cd "$(dirname "$0")/../.." && pwd); o=$top/build/run; v=$top/tests/vm; tmp=$(mktemp -d); mkdir "$tmp/clock"; trap 'rm -rf "$tmp"' EXIT
printf '#!/bin/sh\necho "$1" >> /out/played\n' > "$tmp/pw-play"; chmod 755 "$tmp/pw-play"
vm() { timeout 400 python3 "$v/run.py" "$o/notifications-$1" --gl --sh "$(cat "$v/notifications-$2.sh")" "${@:3}"; }
start=(wait:15 'type:sh /out/t.sh\n')

service() {
	printf '%s\n' 'unsigned notify_post(const char *);' 'int main(int c, char **v) { return c == 2 ? (int)notify_post(v[1]) : 2; }' > "$tmp/post.c"
	"$top/scripts/env.sh" clang -o "$tmp/post" "$tmp/post.c" -L"$top/build/stage/objc/lib" -L"$top/build/stage/lib" -largonobjc \
		-Wl,-rpath-link,"$top/build/stage/lib" -Wl,-rpath,/usr/lib/argonix/lib || return
	vm service service --file "$tmp/post" "${start[@]}" wait:30
}

clicks() {
	vm clicks clicks --file "$tmp/pw-play" --env 'PATH=/out:$PATH' "${start[@]}" \
		wait:4.5 shot:banner click:1650,60 wait:1.2 shot:raised move:1700,60 wait:.5 click:1860,78 wait:1.2 move:1700,60 wait:.5 click:1571,39 \
		wait:1.3 rclick:1880,12 wait:3 shot:quiet wait:5.5 shot:dark click:1880,12 wait:1 shot:dark-center wait:1
}

more() {
	cc -O1 -Wall -o "$tmp/touchpad" "$v/touchpad.c" && cp "$v/notifications-prepare.sh" "$tmp/prepare.sh" || return
	vm more more --file "$tmp/touchpad" --file "$tmp/prepare.sh" "${start[@]}" \
		wait:3.4 move:1700,60 wait:.6 click:1860,78 wait:.6 'type:yes fine' wait:.3 shot:reply key:ret wait:.6 shot:replied \
		wait:3.5 move:1700,60 wait:2.8 shot:swipe wait:2.2 shot:swiped wait:3 click:1880,12 wait:1 shot:history
}

schedule() {
	printf '%s\n' 'while sleep .1; do [ -f /out/time ] && { date -s "$(cat /out/time)"; rm -f /out/time; }; done &' > "$tmp/clock/prepare.sh"
	vm schedule schedule --file "$tmp/clock/prepare.sh" "${start[@]}" wait:42
}

own() {
	local base; base=$(sed -n 's/^base = //p' "$top/build/build.ninja")
	"$top/scripts/env.sh" sh -c "clang -x objective-c $base -w -c $v/notifier.m -o $tmp/n.o" && "$top/scripts/env.sh" clang -o "$tmp/notifier" "$tmp/n.o" \
		-L"$top/build/stage/lib" -L"$top/build/stage/objc/lib" -Wl,--no-as-needed -lAppKit -lFoundation -lCoreFoundation -largonobjc -lobjc -ldispatch \
		-lBlocksRuntime -Wl,-rpath-link,"$top/build/stage/lib" || return
	sed 's/NotificationCenter</Notifier</; s/Notification Center/Notifier/; /LSUIElement/,+1d' "$top/linux/notifications/Info.plist" > "$tmp/Info.plist"
	vm own own --file "$tmp/pw-play" --env 'PATH=/out:$PATH' --file "$tmp/notifier" --file "$tmp/Info.plist" "${start[@]}" \
		wait:2.5 click:1300,900 wait:.3 move:1700,60 wait:.6 shot:own click:1860,95 wait:.6 type:hi key:ret wait:1 shot:answered wait:7 shot:settings click:633,839 wait:.8 shot:page \
		click:800,610 wait:.4 click:1320,652 wait:.5 click:800,566 wait:.5 shot:open click:1320,688 wait:.5 click:1280,648 wait:.6 shot:menu \
		click:1260,626 wait:.6 shot:chosen wait:1.6 shot:after wait:4
}

parts=("$@"); [ $# -gt 0 ] || parts=(more own schedule service clicks)
rm -f "$tmp/all"
for ((i = 0; i < ${#parts[@]}; i += 3)); do
	for p in "${parts[@]:i:3}"; do $p & done; wait
done
for p in "${parts[@]}"; do echo "-- $p"; cat "$o/notifications-$p/result"; done | tee "$tmp/all"
[ "$(grep -c '^done' "$tmp/all")" = ${#parts[@]} ] && ! grep -q '^FAIL' "$tmp/all"
