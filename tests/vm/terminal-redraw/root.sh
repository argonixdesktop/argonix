# what Terminal takes for a small animation in a window full of text. Runs as root beside the session with
# run.py --systemd --file root.sh --file spin.sh wait:12 'type:bash /out/spin.sh' key:ret done:50
until [ -e /tmp/spinning ]; do sleep .3; done; sleep 2; p=$(pgrep -x Terminal | head -1)
t() { sed 's/.*) //' /proc/$p/stat | awk '{print $12 + $13}'; }
a=$(t); sleep 10; b=$(t); c=$(( (b - a) * 10 / 10 ))
echo "Terminal takes $((c / 10)).$((c % 10)) % of a processor"; [ $c -lt 40 ] && echo "PASS: a small change costs little" || echo "FAIL: a small change costs little"
if command -v perf > /dev/null; then perf record -q -F 999 --call-graph dwarf,16384 -p $p -o /tmp/p.data -- sleep 5; perf report -i /tmp/p.data --no-children -g none --percent-limit 1.5 2>/dev/null | grep -v '^#' | grep . > /out/flat.txt; perf report -i /tmp/p.data --children -g none --percent-limit 5 2>/dev/null | grep -v '^#' | grep . > /out/tree.txt; fi
echo done
