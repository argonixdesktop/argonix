# Screenshot on two displays: an area copied, a display saved, a film with sound. See run.sh
h=/home/tester; mkdir -p /tmp/s; bsdtar -xf /out/wf-recorder*.zst -C /tmp/s && cp -an /tmp/s/usr/. /usr/
check() { for i in $(seq 40); do eval "$2" && { echo "PASS: $1"; return; }; sleep .2; done; echo "FAIL: $1"; }
while ! pgrep -u tester -x bash > /dev/null; do sleep .1; done; sleep 2
P=$(pgrep -u tester -x Dock | head -1); mapfile -d '' -t v < /proc/$P/environ
as() { (cd $h; runuser -u tester -- env -i "${v[@]}" "$@"); }
as pipewire > /dev/null 2>&1 & sleep .7; as wireplumber > /dev/null 2>&1 & as pipewire-pulse > /dev/null 2>&1 & sleep 1.5
as pactl load-module module-null-sink sink_name=loud > /dev/null; as pactl set-default-sink loud
shot() { as /argon/Applications/Utilities/Screenshot.app/Contents/MacOS/Screenshot >> /out/shot.log 2>&1 & }
shot; sleep 2; touch /out/ready
while [ ! -e /out/copied.png ]; do sleep .1; done
check 'it stays for the clipboard, without a window' 'sleep 7; pgrep -x Screenshot > /dev/null'
as timeout 5 wl-paste -t image/png > /tmp/pasted.png; check 'and is pasted elsewhere, as large as the area' 'file /tmp/pasted.png | grep -q "600 x 40[01]"'
as sh -c 'echo words | wl-copy'; check 'it leaves when something else is copied' '! pgrep -x Screenshot > /dev/null'
touch /out/second; shot
while [ ! -e /out/saved.png ]; do sleep .1; done
check 'the second display is saved' 'f=$(ls $h/Desktop/Screenshot*.png) && file "$f" && ! file "$f" | grep -q "1920 x 1080"'
cp $h/Desktop/Screenshot*.png /out/desktop.png
sleep 6; ffmpeg -v error -f lavfi -i sine=f=440:d=30 /tmp/tone.wav; as paplay /tmp/tone.wav & shot; sleep 2; touch /out/third
while [ ! -e /out/film.png ]; do sleep .1; done; check 'a film is being made' 'pgrep -x wf-recorder > /dev/null'
sleep 4; touch /out/stop; while [ ! -e /out/stopped.png ]; do sleep .1; done
check 'it ends with the Stop in the menu bar' '! pgrep -x wf-recorder > /dev/null'
f=$(ls $h/Desktop/Recording*.mp4); cp "$f" /out/film.mp4; ffprobe -v error -show_entries stream=codec_name,width,height,pix_fmt:format=duration -of compact "$f"
check 'with picture' 'ffprobe -v error -show_entries stream=width,height -of csv=p=0 "$f" | grep -q "^600,400"'
check 'and sound' 'ffmpeg -i "$f" -af volumedetect -vn -f null - 2>&1 | grep max_volume | grep -qv -- "-91"'
ffmpeg -v error -y -ss 2 -i "$f" -frames:v 1 /out/frame.png
sleep 5; shot; sleep 2; touch /out/fourth; while [ ! -e /out/again.png ]; do sleep .1; done; check 'another film' 'pgrep -x wf-recorder > /dev/null'
sleep 2; shot; sleep 2; check 'starting Screenshot again ends it' '! pgrep -x wf-recorder > /dev/null && [ $(ls $h/Desktop/Recording*.mp4 | wc -l) = 2 ]'
sleep 8; ps -eo pid,comm | grep Screenshot; coredumpctl --no-pager 2>&1 | tail -2; cat /out/shot.log; echo done
