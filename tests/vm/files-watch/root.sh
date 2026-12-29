# run with: run.sh OUTDIR
h=/home/tester; d=$h/Many; mkdir -p $d; for i in 01 02 03 04 05 06; do echo $i > $d/f$i.txt; done; chown -R tester:tester $h
until_() { for i in $(seq 100); do eval "$1" && return 0; sleep .2; done; return 1; }
check() { until_ "$2" && echo "PASS: $1" || echo "FAIL: $1 ($(ls $h $d | tr '\n' ' '))"; touch /out/step$3; }
ticks() { awk '{ print $14 + $15 }' /proc/$(pgrep -x Finder | head -1)/stat; }
while ! pgrep -u tester -x bash > /dev/null; do sleep .2; done; sleep 4
echo '/argon/System/Library/CoreServices/Argonix.app/Contents/MacOS/Argonix do file /home/tester/Many; touch /out/opened' > /tmp/o; touch /out/ready
until_ '[ -e /out/picked.png ]'; echo new > $d/a-new.txt; rm $d/f02.txt; chown tester $d/a-new.txt; touch /out/changed
check 'what was picked stays picked, and is what gets compressed' '[ "$(bsdtar -tf $d/Archive.zip 2>/dev/null | sort | tr "\n" " ")" = "f03.txt f04.txt " ]' 1
until_ '[ -e /out/zipped.png ]'; mkdir /tmp/big; for i in $(seq 5000); do echo > /tmp/big/n$i; done; cp /tmp/big/* $d/; touch /out/full
sleep 4; a=$(ticks); for i in $(seq 40); do echo > $d/more$i; sleep .25; done; b=$(ticks); echo "5000 files, one more four times a second: $(( (b - a) / 10 ))% of a core"
sleep 6; a=$(ticks); sleep 10; b=$(ticks); echo "at rest: $(( b - a )) ticks in ten seconds"; touch /out/busy
until_ '[ -e /out/many.png ]'; rm -r $d; touch /out/removed
until_ '[ -e /out/home.png ]'; echo done
