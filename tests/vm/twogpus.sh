[ -e /out/.argon-vm ] || { echo "This belongs inside the test VM, see TESTING.md" >&2; exit 1; }
# a computer with two GPUs: moving the desktop to the second one and back, and the first one failing. Results in /out/result
exec > /out/result 2>&1
g=/argon/bin/argon-gpu
is() { $g | grep -q "^node $1" && echo "PASS: $2" || { echo "FAIL: $2"; $g; }; }
shot() { touch /out/$1.want; for i in $(seq 80); do [ -e /out/$1.png ] && break; sleep .1; done; }
$g; first=$($g | sed -n 's/^display //p'); second=$($g | sed -n 's/^gpu //p' | grep -v "^$first\$")
kcalc & weston-simple-egl & sleep 3
is $first "the display's own GPU draws"
$g use $second; sleep 1; is $second "moved to the second GPU"; shot second
$g use auto; sleep 1; is $first "and back"
fail() { python3 -c "import socket,os; s=socket.socket(socket.AF_UNIX); s.connect(os.environ['XDG_RUNTIME_DIR']+'/argon/gpu'); s.sendall(b'fail'); s.recv(9)"; sleep .4; }
fail; fail; fail; sleep 1; is $second "the first GPU keeps failing, the second one draws"; shot failed
sleep 15; is $first "back on the first after its rest"
kill -0 %1 && kill -0 %2 && echo "PASS: both programs still run"; echo done
