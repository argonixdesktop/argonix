# run with: run.sh OUTDIR
h=/home/tester; mkdir -p $h/Desktop; for i in 1 2 3 4 5 6; do echo $i > $h/Desktop/d$i.txt; done; chown -R tester:tester $h
until_() { for i in $(seq 75); do eval "$1" && return 0; sleep .2; done; return 1; }
check() { until_ "$2" && echo "PASS: $1" || echo "FAIL: $1 ($(ls $h/Desktop | tr '\n' ' '))"; touch /out/step$3; }
in_zip() { [ "$(bsdtar -tf $h/Desktop/Archive.zip 2>/dev/null | sort | tr -dc '0-9')" = "$1" ] && rm $h/Desktop/Archive.zip; }
while ! pgrep -u tester -x bash > /dev/null; do sleep .2; done; sleep 4; touch /out/ready
# a file that comes while the band is drawn
(until_ '[ -e /out/step2 ]'; for i in $(seq 100); do [ -e /out/band.png ] && break; sleep .1; done; echo new > $h/Desktop/late.txt; chown tester $h/Desktop/late.txt) &
check 'control on the desktop' 'in_zip 13' 1
check 'shift on the desktop' 'in_zip 234' 2
check 'a band on the desktop, more with control' 'in_zip 1236' 3
check 'the desktop has the keyboard: Return renames' '[ -e $h/Desktop/renamed.txt ] && ! [ -e $h/Desktop/d5.txt ]' 4
check 'Terminal has it again after a click' '[ "$(cat /tmp/typed 2>/dev/null)" = yes ]' 5
