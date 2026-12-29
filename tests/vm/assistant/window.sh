. /out/lib.sh
modprobe uinput
cat > /tmp/keys.py <<'P'
import fcntl, os, struct, sys, time
f = os.open('/dev/uinput', os.O_WRONLY); fcntl.ioctl(f, 0x40045564, 1)
for k in range(1, 249): fcntl.ioctl(f, 0x40045565, k)
os.write(f, struct.pack('80sHHHHI', b'Test keys', 3, 1, 1, 1, 0) + bytes(4 * 64 * 4)); fcntl.ioctl(f, 0x5501)
def ev(c, v): os.write(f, struct.pack('llHHi', 0, 0, 1, c, v)); os.write(f, struct.pack('llHHi', 0, 0, 0, 0, 0))
for line in sys.stdin: ev(125, 1); time.sleep(.05); ev(57, 1); time.sleep(float(line)); ev(57, 0); time.sleep(.03); ev(125, 0); print('ok', flush=True)
P
coproc K { python3 /tmp/keys.py; }
space() { echo "$1" >&${K[1]}; read -r _ <&${K[0]}; }
until_ '[ -S /run/user/1000/argonix-assistant.sock ]'; sleep .5
call set '{"address":"localhost:8099","service":"own","on":true}' > /dev/null; call set '{"models":{"own":"test-large"}}' > /dev/null; sleep 2
space .05; sleep 1.2; shot lookout; space .05; sleep .8
space .8; sleep .8; shot held; space .05; sleep .8
touch /out/open1; sleep 2; shot open; touch /out/type1; until_ 'grep -q "sky blue" /tmp/asked 2>/dev/null' 40; check "its icon opens it, typing asks" 'grep -q "why is the sky blue" /tmp/asked'
sleep 2.5; shot answer; touch /out/type2; until_ '[ "$(stat -c %a /home/tester/Documents/old.txt)" ] && grep -q "delete the old" /tmp/asked' 40; sleep 1.6; shot card
check "nothing goes before the yes" '[ -e /home/tester/Documents/old.txt ]'; touch /out/yes; until_ '[ ! -e /home/tester/Documents/old.txt ]' 30; check "a click on yes does it" '[ ! -e /home/tester/Documents/old.txt ]'; sleep 1.2; shot trashed
touch /out/type3; until_ 'grep -q "run the command" /tmp/asked' 40; sleep 1.6; shot command; touch /out/no; sleep 1.5; check "a click on no leaves it" 'grep -q "run the command" /tmp/asked && [ ! -e /home/tester/made ]'; sleep .5; shot refused
touch /out/type4; until_ 'grep -q timer /tmp/asked' 40; until_ 'grep -q dark /tmp/asked' 40; sleep 2.8; shot dark; check "a timer is set" '[[ "$(call state)" == *pasta* ]]' 'call state'
sleep 13; shot gone; touch /out/type5; sleep 6; shot long; touch /out/esc; sleep 1.5; shot closed; touch /out/icon; sleep 2.5; shot icon; touch /out/esc2; sleep 1
pkill -x neuswc -SEGV || pkill -SEGV -f 'bin/argon$'; sleep 7; call ask '{"text":"after the crash"}' > /dev/null; sleep 2.5; shot crash; check "one window program after a crash" '[ $(pgrep -xc Argonix) = 1 ]' 'pgrep -a Argonix'
loginctl lock-session "$(loginctl list-sessions --no-legend | awk '$3=="tester"{print $1; exit}')"; sleep 2; check "locked, it does not listen" '[[ "$(call ask "{\"text\":\"hello\"}" 2>&1)" == *locked* ]]' 'call state'; shot locked
echo; ps -eo rss=,args= | grep -i '[a]rgonix-assistant$\|[M]acOS/Argonix'; ls /var/lib/systemd/coredump 2>/dev/null; echo done
