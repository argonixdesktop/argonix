# run with: run.sh OUTDIR. The window only reads the folder with the snapshots, so plain folders do. The real ones: tests/vm/history
h=/home/tester; k=/run/argonix-history; now=$(date +%s)
mkdir -p $h/Desktop; echo "the text of now" > $h/Desktop/letter.txt; echo x > $h/Desktop/other.txt
one() { mkdir -p $k/$1/tester/Desktop; printf '%s\n' "$2" "and a second line" > $k/$1/tester/Desktop/letter.txt; touch -d @$(($1 - 60)) $k/$1/tester/Desktop/letter.txt; }
one $((now - 7200)) "from two hours ago"; one $((now - 90000)) "from yesterday"; one $((now - 604800)) "from last week"
echo gone > $k/$((now - 7200))/tester/Desktop/thrown-away.txt; chown -R tester:tester $h $k/*/tester
until_() { for i in $(seq 90); do eval "$1" && return 0; sleep .2; done; return 1; }
check() { until_ "$2" && echo "PASS: $1" || echo "FAIL: $1 ($(ls $h/Desktop | tr '\n' ' '))"; touch /out/step$3; }
while ! pgrep -u tester -x bash > /dev/null; do sleep .2; done; sleep 4; touch /out/ready
check 'a copy of an earlier version' 'grep -q "from yesterday" $h/Desktop/letter\ \(*.txt' 1
check 'an earlier version is back' 'grep -q "from yesterday" $h/Desktop/letter.txt' 2
check 'the one before it is in the Trash' 'grep -q "text of now" $h/.local/share/Trash/files/letter.txt' 3
check 'a deleted file is back' '[ -e $h/Desktop/thrown-away.txt ]' 4
