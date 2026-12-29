[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# what programs in Terminal copy (OSC 52), what the mouse selects, and both again after the compositor crashed
o() { printf "printf '\\033]52;%s;%s\\007'\n" "$1" "$2" > "/tmp/$3"; }
o c "$(printf 'touch /tmp/ok-program' | base64 -w0)" a
o c '?' q; o p "$(printf 'touch /tmp/bad-primary' | base64 -w0)" p; o c '!!!' x
o c "$(printf 'touch /tmp/ok-hidden \033[201~\001' | base64 -w0)" h
o c "$(printf 'touch /tmp/ok-after' | base64 -w0)" b
printf '      touch /tmp/ok-mouse\n' > /tmp/m; chmod 644 /tmp/?
ready() { while ! pgrep -x neuswc > /dev/null || ! pgrep -x Dock > /dev/null || ! pgrep -x Terminal > /dev/null; do sleep .2; done; }
ready; sleep 5; touch /out/up
for i in $(seq 300); do [ -e /out/before.png ] && break; sleep .2; done
terminal=$(pgrep -x Terminal); old=$(pgrep -x neuswc); kill -SEGV "$old"; sleep 2; ready; sleep 6; touch /out/back
for i in $(seq 300); do [ -e /out/end.png ] && break; sleep .2; done
[ "$(pgrep -x neuswc)" != "$old" ] && [ "$(pgrep -x Terminal)" = "$terminal" ] && echo "PASS: the same Terminal on another compositor" || echo "FAIL: Terminal or compositor"
for n in program hidden mouse after shift interrupt window; do [ -e /tmp/ok-$n ] && echo "PASS: pasted, $n" || echo "FAIL: not pasted, $n"; done
[ -e /tmp/bad-interrupt ] && echo 'FAIL: Ctrl-C did not interrupt'
ls /tmp/bad-primary 2>/dev/null && echo "FAIL: the middle button's text on the clipboard"; echo done
