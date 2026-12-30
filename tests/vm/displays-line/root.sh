# opens Settings > Displays with two displays of different height. run.sh does the rest
f=/home/tester/.config/org.puredarwin.Settings.plist
while ! pgrep -x Dock > /dev/null; do sleep .3; done; sleep 4
python3 -I -c "import plistlib; plistlib.dump({'OpenPane': 'displays'}, open('$f', 'wb'))"; chown tester: $f
touch /out/ready; while [ ! -e /out/end.png ]; do sleep .3; done
find /home/tester/.config /home/tester/.local /etc/argonix -name '*isplays*' 2> /dev/null | while read -r p; do echo "== $p"; head -c 700 "$p"; echo; done
echo done
