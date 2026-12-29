# run with: run.sh OUTDIR
h=/home/tester; mkdir -p $h/Many/00-box; for i in $(seq -w 1 60); do echo $i > "$h/Many/f$i.txt"; done; chown -R tester:tester $h
until_() { for i in $(seq 60); do eval "$1" && return 0; sleep .2; done; return 1; }
check() { until_ "$2" && echo "PASS: $1" || echo "FAIL: $1 (folder: $(ls $h/Many | tr '\n' ' ' | cut -c1-300) | box: $(ls $h/Many/00-box | tr '\n' ' '))"; touch /out/step$3; }
box() { [ "$(ls $h/Many/00-box | tr -dc '0-9\n' | tr '\n' ' ')" = "$1 " ]; }
while ! pgrep -u tester -x bash > /dev/null; do sleep .2; done; sleep 4; echo '/argon/System/Library/CoreServices/Argonix.app/Contents/MacOS/Argonix do file /home/tester/Many; touch /out/opened' > /tmp/o; touch /out/ready
check 'control adds single ones and takes them away again' 'box "01 03 08"' 1
check 'shift picks a run, and a shorter one from the same start' 'box "01 02 03 04 05 06 07 08"' 2
check 'control and shift add a run' 'box "01 02 03 04 05 06 07 08 09 13 14 15"' 3
check 'a band picks what it touches, compressed from the menu' '[ "$(bsdtar -tf $h/Many/Archive.zip 2>/dev/null | sort | tr "\n" " ")" = "f10.txt f11.txt f12.txt " ]' 4
check 'extracted from the menu' '[ "$(cat $h/Many/Archive/f1[012].txt 2>/dev/null | tr "\n" " ")" = "10 11 12 " ]' 5
check 'nothing else was touched' '[ "$(ls $h/Many | wc -l)" = 51 ] && [ -z "$(find $h/Many -name ".argonix*")" ]' 6
