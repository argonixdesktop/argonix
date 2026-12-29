# mic.sh, in the VM: the microphone without the fans. /out/noisy.wav is a voice next to a fan, stereo, 48 kHz, its first two seconds only the fan
. /out/lib.sh
[ -e /out/voice.tar ] && { mkdir -p /tmp/v; tar -xf /out/voice.tar -C /tmp/v; as mkdir -p /home/tester/.local/share/argonix; cp -r /tmp/v/got /home/tester/.local/share/argonix/voice; chown -R tester: /home/tester/.local; }
as pactl unload-module module-null-sink; for n in speaker room; do as pactl load-module module-null-sink sink_name=$n > /dev/null; done; as pactl load-module module-remap-source master=room.monitor source_name=hw > /dev/null; as pactl set-default-sink speaker; sleep 1
M=/argon/bin/argonix-mic; as $M again; until_ '[ "$(as pactl get-default-source)" = argonix-mic ]' 80
check "it is the microphone programs get" '[ "$(as pactl get-default-source)" = argonix-mic ]' 'as pactl get-default-source; as pactl list short sources; cat /home/tester/../../run/user/1000/argon/argonix-mic.log'
check "the assistant finds the real one" '[ "$(as $M which)" = hw ]' 'as $M which'
p=$(pgrep -f '^pipewire -c'); ticks() { awk '{print $14+$15}' /proc/$p/stat; }
a=$(ticks); sleep 4; echo "nobody records: $(( ($(ticks) - a) / 4 )) % of one processor, $(awk '/VmRSS/{print int($2/1024)}' /proc/$p/status) MB"; check "it rests while nobody records" '[ $(( $(ticks) - a )) -lt 12 ]'
as pw-link -l | sed -n 1,20p
as parecord --rate=48000 --channels=1 --file-format=wav /home/tester/clean.wav & as parecord -d hw --rate=48000 --channels=1 --file-format=wav /home/tester/raw.wav & sleep 1; a=$(ticks); s=$(date +%s); as pw-play --target room /out/noisy.wav; echo "$(nproc) processors, $(awk '/VmRSS/{print int($2/1024)}' /proc/$p/status) MB, while recording: $(( ($(ticks) - a) / ($(date +%s) - s) )) % of one processor"; sleep .5; pkill -INT parecord; sleep .5
cp /home/tester/{clean,raw}.wav /out/
as $M off; sleep 1; check "turned off it is gone" '! as pactl list short sources | grep -q argonix-mic'; as $M on; until_ 'as pactl list short sources | grep -q argonix-mic' 40; check "and back again" 'as pactl list short sources | grep -q argonix-mic'
kill -9 $(pgrep -f '^pipewire -c'); sleep 8; check "after a crash too" 'as pactl list short sources | grep -q argonix-mic'
echo done
