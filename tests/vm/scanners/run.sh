#!/bin/bash
# run.sh OUTDIR: Settings > Printers & Scanners with an imitated scanner. SANE comes from pacman's cache, or from the folder in SANE_PACKAGES.
# With the packages of tesseract and leptonica in OCR_PACKAGES every choice in the window is made too, with a page of words
t=$(cd "$(dirname "$0")" && pwd); top=$(cd "$t/../../.." && pwd); o=$(realpath -m "$1"); f=()
if [ -n "${SANE_PACKAGES:-}" ]; then for p in "$SANE_PACKAGES"/*.pkg.tar.zst; do f+=(--file "$p"); done
else for n in sane sane-airscan; do p=$(ls /var/cache/pacman/pkg/$n-[0-9]*.pkg.tar.zst 2> /dev/null | tail -1); [ -r "$p" ] || { echo "the package of $n is not in the cache"; exit 1; }; f+=(--file "$p"); done; fi
if [ -n "${OCR_PACKAGES:-}" ]; then
    w=$(mktemp -d); trap 'rm -rf "${w:?}"' EXIT; touch "$w/choices"; g=(); for p in "$OCR_PACKAGES"/*.pkg.tar.zst; do g+=(--file "$p"); done
    gs -q -dBATCH -dNOPAUSE -dSAFER -sDEVICE=jpeg -r200 -sPAPERSIZE=letter -sOutputFile="$w/page.jpg" -c '/Helvetica findfont 18 scalefont setfont 72 650 moveto (Dear customer, thank you for your order of 12 boards.) show showpage' || exit 1
    timeout 118 python3 "$top/tests/vm/run.py" "$o-choices" --systemd --file "$t/root.sh" --file "$t/scanner.py" --file "$w/choices" --file "$w/page.jpg" "${f[@]}" "${g[@]}" until:near click:846,1042 wait:6 click:1308,337 wait:3 \
        click:1240,303 wait:.6 click:1240,325 wait:.4 click:1240,337 wait:.6 click:1240,359 wait:.4 click:1240,371 wait:.6 click:1240,393 wait:.4 click:1240,405 wait:.6 click:1240,427 wait:.4 \
        click:1240,699 wait:.6 click:1240,721 wait:.4 click:1240,733 wait:.6 click:1240,755 wait:.4 shot:chosen click:1205,448 wait:4 shot:scanned click:1205,772 wait:2 done:60 > "$o-choices.log" 2>&1 &
fi
timeout 118 python3 "$top/tests/vm/run.py" "$o" --systemd --file "$t/root.sh" --file "$t/scanner.py" "${f[@]}" until:near click:846,1042 wait:6 shot:pane \
    click:1308,337 wait:3 key:ret wait:4 shot:one key:ret wait:4 shot:two click:1205,772 wait:3 until:saved click:594,260 wait:1 shot:closed done:60
wait; [ -z "${OCR_PACKAGES:-}" ] || cat "$o-choices/root.log" >> "$o/root.log"
cat "$o/root.log"; n=1; [ -z "${OCR_PACKAGES:-}" ] || n=2; ! grep -q FAIL "$o/root.log" && [ "$(grep -c '^done' "$o/root.log")" = $n ]
