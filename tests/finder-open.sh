#!/bin/bash
# Run against the staged Finder in a private Wayland and D-Bus session.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd)
out=$(mktemp -d "$top/build/finder-test.XXXXXXXX")
echo "Finder test logs and screenshots in $out"
cat > "$out/finder" <<'START'
#!/bin/bash
set -eu
unset FONTCONFIG_FILE
mkdir -p "$HOME/Downloads" "$XDG_DATA_HOME/applications"
touch "$HOME/Downloads/Test file.txt"
cat > "$XDG_DATA_HOME/applications/test-editor.desktop" <<'ENTRY'
[Desktop Entry]
Type=Application
Name=Test Editor
Exec=/usr/bin/true %f
ENTRY
exec "$ARGON_ROOT/System/Library/CoreServices/Finder.app/Contents/MacOS/Finder" -desktop
START
cat > "$out/check" <<'CHECK'
#!/bin/bash
set -eu
export XDG_CURRENT_DESKTOP=Argonix
config=$ARGON_ROOT/../../packaging/argon
cp "$config/argonix-mimeapps.list" "$XDG_DATA_HOME/applications/"
sed "s|/usr/lib/argonix|$ARGON_ROOT|" "$config/argonix-finder.desktop" > "$XDG_DATA_HOME/applications/argonix-finder.desktop"
update-desktop-database "$XDG_DATA_HOME/applications"
test "$(xdg-mime query default inode/directory)" = argonix-finder.desktop
fm=org.freedesktop.FileManager1
for i in {1..40}; do
    busctl --user status "$fm" >/dev/null 2>&1 && break
    sleep .1
done
call() { busctl --user --timeout=4 call "$fm" /org/freedesktop/FileManager1 "$fm" "$1" ass 1 "$2" ''; }
if call ShowFolders file://example.invalid/tmp 2>"$OUT/rejected"; then exit 1; fi
grep -q "Expected a local file URI" "$OUT/rejected"
call ShowItems "file://$HOME/Downloads/Test%20file.txt"
sleep .4
grim "$OUT/reveal.png"
for key in Return Escape; do
    busctl --user --timeout=4 call org.freedesktop.impl.portal.desktop.argonix /org/freedesktop/portal/desktop \
        org.freedesktop.impl.portal.AppChooser ChooseApplication 'ossasa{sv}' /org/freedesktop/portal/desktop/request/test chrome '' \
        1 test-editor 1 filename s 'Test file.txt' > "$OUT/$key" &
    client=$!
    sleep .6
    grim "$OUT/$key.png"
    # Keep the same virtual keyboard connected across both dialogs.
    if [ "$key" = Return ]; then
        # a key pressed the moment the keyboard is plugged in gets lost
        wtype -s 500 -k Return -s 1300 -k Escape &
    fi
    wait "$client"
done
grep -Fx 'ua{sv} 0 1 "choice" s "test-editor"' "$OUT/Return"
grep -Fx 'ua{sv} 1 0' "$OUT/Escape"
call ShowFolders "file://$HOME/Downloads"
touch "$OUT/passed"
CHECK
chmod +x "$out/finder" "$out/check"
"$top/scripts/nested.sh" "$out" 6 "$out/finder" "$out/check"
cat "$out/check.log"
test -f "$out/passed"
echo PASS
