[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# the GPU fails under a running session, results in /out/result
exec > /out/result 2>&1
ask() { python3 -c "import socket,sys,os; s=socket.socket(socket.AF_UNIX); s.connect(os.environ['XDG_RUNTIME_DIR']+'/argon/gpu'); s.sendall(sys.argv[1].encode()); print(s.makefile().read().strip())" "$1"; }
shot() { touch /out/$1.want; while [ -e /out/$1.want ] || [ ! -e /out/$1.png ]; do sleep .1; done; }
is() { ask status | grep -q "^renderer .*$1" && echo "PASS: $2" || { echo "FAIL: $2"; ask status; }; }
kcalc & weston-simple-egl & sleep 3
is virgl "the GPU draws at the start"; shot start
ask fail; sleep 1; is virgl "after one reset the same GPU draws again"; shot reset
ask fail; sleep .5; ask fail; sleep 1; is CPU "after three in a row the CPU does"; sleep 1; shot cpu
sleep 15; is virgl "the GPU is back after its rest"; shot back
ask 'use cpu'; sleep 1; is CPU "switched to the CPU by hand"
ask 'use auto'; sleep 1; is virgl "and back"
kill -0 %1 && kill -0 %2 && echo "PASS: both programs still run"; shot end
