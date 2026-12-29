mkdir -p /tmp/v; tar -xf /out/voice.tar -C /tmp/v; . /out/lib.sh
as mkdir -p /home/tester/.local/share/argonix; cp -r /tmp/v/got /home/tester/.local/share/argonix/voice; chown -R tester: /home/tester/.local
until_ '[ -S /run/user/1000/argonix-assistant.sock ]'; sleep .5; shot settings
call set '{"address":"localhost:8099","service":"own","on":true,"wake":true}' > /dev/null; call set '{"models":{"own":"test-large"}}' > /dev/null
until_ 'pgrep -x argonix-voice > /dev/null'; sleep 4; shot voice
play() { as pw-play --target mic /tmp/v/"$1"; }
as parecord -d speaker.monitor --file-format=wav /home/tester/heard.wav & sleep .5
as parecord -d mic.monitor --rate=16000 --channels=1 --file-format=wav /home/tester/mic.wav & sleep .5
play silence.wav & sleep 1
play dark.wav & sleep 2.2; shot listening; wait $!; until_ 'grep -qi dark /tmp/asked 2>/dev/null' 60; echo "asked: $(cat /tmp/asked 2> /dev/null)"; check "Hey Argonix in one breath" 'grep -qi dark /tmp/asked'; sleep 1.5; shot dark
until_ '[[ "$(call state)" == *idle* ]]' 60; sleep 1.5
play delete.wav; until_ 'grep -qi delete /tmp/asked' 60; sleep 2; shot card; check "waits for the yes" '[ -e /home/tester/Documents/old.txt ]'; sleep 5; play yes.wav; until_ '[ ! -e /home/tester/Documents/old.txt ]' 40; check "a spoken yes does it" '[ ! -e /home/tester/Documents/old.txt ]' 'cat /tmp/asked; call state'
# talking back and forth it would listen on after its answer
call set '{"flow":false}' > /dev/null; until_ '[[ "$(call state)" == *idle* ]]' 60; sleep 2; n=$(wc -l < /tmp/asked); play other.wav; sleep 5; check "talk that is not for it is left alone" '[ $(wc -l < /tmp/asked) = '$n' ]' 'cat /tmp/asked'
# taught by one voice, it leaves another alone
until_ '[[ "$(call state)" == *idle* ]]' 30; call learn_voice > /dev/null; sleep .5; for i in 0 1 2 3 4; do play me-$i.wav; sleep 1.5; done; check "it learns a voice" '[[ "$(call config)" == *\"knows_me\":\ true* ]]' 'call config'
n=$(wc -l < /tmp/asked); play them-steam.wav; sleep 5; check "another voice is left alone" '[ $(wc -l < /tmp/asked) = '$n' ]' 'cat /tmp/asked'
play me-steam.wav; until_ 'grep -qi steam /tmp/asked' 30; check "the taught one is answered, said as Argo Nix" 'grep -qi steam /tmp/asked' 'cat /tmp/asked'; sleep 4
pkill -INT parecord; sleep .3; cp /home/tester/mic.wav /out/; python3 - <<'P'
import wave, array
w = wave.open('/home/tester/heard.wav'); a = array.array('h', w.readframes(w.getnframes())); print('PASS: it speaks' if max(map(abs, a), default=0) > 2000 else 'FAIL: it speaks', max(map(abs, a), default=0))
P
cp /home/tester/heard.wav /out/; ps -eo rss=,args= | grep -i '[a]rgonix-assistant$\|[M]acOS/Argonix\|[a]rgonix-voice'; p=$(pgrep -x argonix-voice); a=$(awk '{print $14+$15}' /proc/$p/stat); sleep 5; echo "listening in silence: $(( ($(awk '{print $14+$15}' /proc/$p/stat) - a) / 5 )) % of one processor"; echo done
