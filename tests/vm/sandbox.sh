# a program in a sandbox gets no way to look at the screen or to pass for the desktop, one outside does; and X11 programs work
[ -e /out/.argon-vm ] || exit 1
exec > /out/result 2>&1
in=$(unshare -r -m python3 -I /out/sandbox-globals.py); out=$(python3 -I /out/sandbox-globals.py)
case $in in *zwlr*|*pd_*|*ext_session*|'') echo "FAIL inside: $in" ;; *) echo "PASS inside: $in" ;; esac
case $out in *zwlr_screencopy*ext_session*|*ext_session*zwlr_screencopy*) echo "PASS outside" ;; *) echo "FAIL outside: $out" ;; esac
unshare -r -m grim /tmp/in.png 2> /dev/null; [ -e /tmp/in.png ] && echo "FAIL the screen was captured from inside" || echo "PASS no picture of the screen from inside"
grim /tmp/out.png && echo "PASS a picture from outside" || echo "FAIL a picture from outside"
/out/x11
echo end
