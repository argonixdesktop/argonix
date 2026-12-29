#!/bin/bash
# Run commands in a headless sway of its own, away from the desktop: private HOME, runtime directory and D-Bus.
# usage: nested.sh OUTDIR SECONDS app-path...   logs and shot.png land in OUTDIR
set -uo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); out=$(realpath -m "$1"); secs=$2; shift 2
rm -rf "$out/run" "$out/home"; mkdir -p "$out/run" "$out/home"; chmod 700 "$out/run"
cat > "$out/inner.sh" <<'I'
cd "$HOME"
printf 'output HEADLESS-1 resolution 1920x1080\nxwayland disable\nfocus_follows_mouse no\nfor_window [app_id=".*"] floating enable\n' > "$OUT/sway.conf"
sway -c "$OUT/sway.conf" > "$OUT/sway.log" 2>&1 & S=$!
for i in $(seq 50); do W=$(ls "$XDG_RUNTIME_DIR" | grep -m1 '^wayland-[0-9]*$') && break; sleep .1; done
export WAYLAND_DISPLAY=$W
i=0; for a in "$@"; do n=$(basename "$a"); "$a" > "$OUT/$n.log" 2>&1 & P[i]=$!; N[i]=$n; i=$((i+1)); sleep .5; done
sleep "$SECS"
grim "$OUT/shot.png"
for k in "${!P[@]}"; do if kill -0 ${P[k]} 2>/dev/null; then echo "${N[k]}: running"; else wait ${P[k]}; echo "${N[k]}: exited $?"; fi; done
kill ${P[@]} 2>/dev/null; sleep .3; kill $S; wait 2>/dev/null
I
exec "$top/scripts/env.sh" env -u DISPLAY -u WAYLAND_DISPLAY -u SWAYSOCK HOME="$out/home" XDG_RUNTIME_DIR="$out/run" OUT="$out" SECS="$secs" \
    XDG_CONFIG_HOME="$out/home/.config" XDG_CACHE_HOME="$out/home/.cache" XDG_DATA_HOME="$out/home/.local/share" \
    ARGON_ROOT="$top/build/stage" FONTCONFIG_FILE="$top/build/stage/etc/fonts/argon.conf" \
    WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman LIBSEAT_BACKEND=noop \
    timeout $((secs+30)) dbus-run-session -- bash "$out/inner.sh" "$@"
