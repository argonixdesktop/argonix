# the assistant in the desktop, runs as root beside the session. The microphone is a sink that sounds are played into
as() { runuser -u tester -- env HOME=/home/tester XDG_RUNTIME_DIR=/run/user/1000 "$@"; }
check() { eval "$2" && echo "PASS: $1" || echo "FAIL: $1 ${3:+($(eval "$3"))}"; }
call() { as /argon/bin/argonix-assistant call "$@"; }
until_() { for i in $(seq ${2:-60}); do eval "$1" && return 0; sleep .2; done; return 1; }
shot() { touch /out/$1.want; until_ "[ -e /out/$1.png ]" 30; }
while ! pgrep -x MenuBar > /dev/null; do sleep .2; done
python3 /out/ai.py & sleep 2
as mkdir -p /home/tester/Documents; echo x | as tee /home/tester/Documents/old.txt > /dev/null
if [ -d /out/voice ]; then
    as mkdir -p /home/tester/.local/share/argonix; as cp -r /out/voice /home/tester/.local/share/argonix/voice
fi
(as pipewire & sleep .7; as wireplumber & as pipewire-pulse &) 2> /dev/null; sleep 2.5
for n in speaker mic; do as pactl load-module module-null-sink sink_name=$n > /dev/null; done; sleep 1
as pactl set-default-sink speaker; as pactl set-default-source mic.monitor
echo 'exec /argon/Applications/Settings.app/Contents/MacOS/Settings assistant' > /tmp/s; touch /out/ready
