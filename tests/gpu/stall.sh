#!/bin/bash
# What keeps the compositor from input, and for how long. It runs beside the session on the real GPUs with displays of its own that
# nobody sees. usage: [HOLD=ms] [SEAT=1] [ARGON_CURSOR_WITH_FRAMES=0] stall.sh windows|terminal|chrome|displays|forcequit [STAGE]
set -uo pipefail
top=$(cd "$(dirname "$0")/../.." && pwd); what=$1; stage=$(realpath "${2:-$top/build/stage}"); out=${OUT:-$(mktemp -d)}; mkdir -p "$out/home"; mkdir -pm 700 "$out/run"
gcc -shared -fPIC -O1 -w -D_GNU_SOURCE -o "$out/stall.so" "$top/tests/gpu/stall.c" $(pkg-config --cflags libdrm libinput libseat wayland-server) -ldl -lm || exit 1
[ "$what" = terminal ] && echo 'i=0; while :; do echo "$((i++)) the quick brown fox jumps over the lazy dog, again and again"; sleep .02; done' > "$out/home/.bashrc"
env -i PATH=/usr/bin HOME="$out/home" SHELL=/bin/bash XDG_RUNTIME_DIR="$out/run" LANG=C.UTF-8 ARGON_ROOT="$stage" out="$out" what="$what" STALLS="$out/stalls" FROM=5 TO=20 ${HOLD:+HOLD=$HOLD} ${SEAT:+SEAT=$SEAT} ${ARGON_CURSOR_WITH_FRAMES:+ARGON_CURSOR_WITH_FRAMES=$ARGON_CURSOR_WITH_FRAMES} \
    $(case $what in windows | forcequit) ;; *) echo DRAG=1;; esac) $([ $what = forcequit ] && echo KEYS=12 HANG=$out/hang) FONTCONFIG_FILE="$stage/etc/fonts/argon.conf" LIBSEAT_BACKEND=noop ARGON_DISPLAY_FILE="$out/display" timeout 30 dbus-run-session -- bash -c '
    LD_PRELOAD=$out/stall.so "$ARGON_ROOT/bin/neuswc" > "$out/log" 2>&1 & c=$!
    for i in $(seq 80); do [ -s "$out/display" ] && break; sleep .1; done
    # without a desktop of its own everything below would find the real one
    unset DISPLAY; export WAYLAND_DISPLAY="$out/no-desktop"; alive() { kill -0 $c 2> /dev/null && [ -s "$out/display" ]; }
    alive || { echo "the test desktop did not start" >> "$out/log"; exit 1; }; set -a; . "$out/display"; set +a
    x=0; set --; while read -r name rest; do case "$rest" in *3840x*) set -- "$name" scale 1.55 at 0,0 "$@"; x=1;; esac; done < <("$ARGON_ROOT/bin/argon-displays")
    [ $x = 0 ] || "$ARGON_ROOT/bin/argon-displays" "$@" > "$out/displays.log" 2>&1; "$ARGON_ROOT/bin/argon-displays" >> "$out/displays.log"
    node=$(grep -om1 "/dev/dri/renderD[0-9]*" "$out/log")
    app() { "$ARGON_ROOT/$1/$2.app/Contents/MacOS/$2" ${3:+"$3"} > /dev/null 2>&1 & }; cs=System/Library/CoreServices
    export ARGON_KEPT=1; app $cs Finder -desktop; app $cs Dock; app $cs MenuBar; app $cs pddecor; app $cs ForceQuit; unset ARGON_KEPT; sleep 1
    case $what in
    terminal) app Applications/Utilities Terminal;;
    chrome) google-chrome-stable --user-data-dir="$out/profile" --no-first-run --no-default-browser-check --ozone-platform=wayland --render-node-override="$node" \
        "--app=data:text/html,<canvas id=c width=1100 height=800></canvas><script>g=c.getContext(\"2d\");n=0;(function f(){n++;g.clearRect(0,0,1100,800);for(i=0;i<300;i++){g.fillStyle=\"hsl(\"+(i+n)+\",80%25,60%25)\";g.fillRect(500+400*Math.sin(n/50+i),400+300*Math.cos(n/40+i*2),30,30)}requestAnimationFrame(f)})()</script>" > "$out/chrome.log" 2>&1 &;;
    # the menu bar and one program are stuck, and with that one the whole desktop
    forcequit) app Applications/Utilities Terminal; sleep 1; "$ARGON_ROOT/Applications/Utilities/System Monitor.app/Contents/MacOS/System Monitor" > /dev/null 2>&1 & v=$!; sleep 5; m=$(pgrep -P $$ MenuBar) && kill -STOP $m && echo "stopped MenuBar: $(cut -d" " -f3 /proc/$m/stat)" >> "$out/session.txt"; echo $v > "$out/hang"; sleep 7;;
    windows) sleep 3; for n in 1 2 3 4; do app Applications/Utilities Terminal; sleep 2; kill $!; sleep .8; done;;
    displays) app Applications/Utilities Terminal; d="$ARGON_ROOT/bin/argon-displays"; last=$("$d" | tail -1 | cut -d" " -f1); sleep 4
        for i in $(seq 12); do alive || break; "$d" $last off; sleep .1; "$d" $last on; sleep .1; "$d" $last scale 1.$i; sleep .1; "$d" $last mode 1280x720; sleep .2; "$d" $last mode 1920x1080; sleep .2; done >> "$out/displays.log" 2>&1
        "$d" >> "$out/displays.log"; kill -TERM $c; wait $c; echo "ended with $?" >> "$out/log"; exit;;
    esac
    sleep 4; grim -c -s 1 "$out/shot.png" & wait $c; kill $(jobs -p) 2> /dev/null' < /dev/null > "$out/session.log" 2>&1
grep -E "BENCH|SHOWN|SEAT|input waited|ended with|HANG|stuck|does not hear|closed for" "$out/log" | sort | uniq -c | sort -rn | head -6; grep -qE "BENCH|ended" "$out/log" || tail -5 "$out/log"; python3 "$top/tests/gpu/stall.py" "$out/stalls" "$stage"
