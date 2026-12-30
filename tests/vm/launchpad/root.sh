# run with: run.sh OUTDIR. A few programs of its own, so the places are the same everywhere
p=/home/tester/.config/org.argonix.Launchpad.plist
order() { python3 -I -c "import plistlib; print(plistlib.load(open('$p','rb')).get('Order'))" 2>/dev/null; }
seen() { while [ ! -e /out/$1.png ]; do sleep .2; done; sleep .3; }
want() { case $(order) in $2) echo "PASS: $1" ;; *) echo "FAIL: $1"; order ;; esac; }
while ! pgrep -x Dock > /dev/null; do sleep .2; done; sleep 4; touch /out/ready
seen moved;  want "dragging changes the order" "*Calendar.app*cmake-gui*Calculator.app*"
seen named;  want "one on another is a folder with a name" "*{*'apps': \[*foot*foot*\], 'name': 'Feet'}*"
seen out;    want "one was dragged out of it" "*{'apps': \['*foot*.desktop'\], 'name': 'Feet'}*"
seen fed;    want "a folder waits for what comes to it" "*{'apps': \['*foot*.desktop', *\], 'name': 'Feet'}*"
seen opened; pgrep -x Calculator > /dev/null && echo "PASS: the program started" || echo "FAIL: the program did not start"
echo done
