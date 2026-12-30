# the Dock at the left or right, and programs opened at login. See run.sh
h=/home/tester; p=$h/.config; e=$(cat /out/edge); mkdir -p $p; f=$p/org.puredarwin.Dock.plist
{ echo '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict>'
  echo "<key>Position</key><string>$e</string><key>LoginApps</key><array><string>/Applications/Calculator.app</string></array>"
  [ $e != left ] && echo '<key>AutoHide</key><true/>'
  echo '</dict></plist>'; } > $f
echo '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>OpenPane</key><string>dock</string></dict></plist>' > $p/org.puredarwin.Settings.plist
chown -R tester:tester $h
check() { for i in $(seq 50); do eval "$2" && { echo "PASS: $1"; return; }; sleep .2; done; echo "FAIL: $1"; }
while ! pgrep -u tester -x bash > /dev/null; do sleep .1; done
# it may have read its settings before they were there
[ -e /tmp/again ] || { pkill -x Dock; touch /tmp/again; }
check 'a chosen program is opened at login' 'pgrep -x Calculator > /dev/null'
sleep 1; pkill -x Calculator; pkill -x Dock; sleep 5; check 'but not again when only the Dock comes back' '! pgrep -x Calculator > /dev/null && pgrep -x Dock > /dev/null'
touch /out/ready
P=$(pgrep -u tester -x Dock | head -1); mapfile -d '' -t v < /proc/$P/environ
if [ $e = left ]; then
    while [ ! -e /out/menu.png ]; do sleep .2; done
    check 'the menu takes it off the list' '! grep -a -A3 LoginApps $f | grep -q Calculator'
    cat $f;     (cd $h; runuser -u tester -- env -i "${v[@]}" /argon/Applications/Settings.app/Contents/MacOS/Settings > /out/settings.log 2>&1) & sleep 4; touch /out/settings
    while [ ! -e /out/last.png ]; do sleep .2; done; echo "position: $(grep -a -A1 Position $f | tail -1)"
else while [ ! -e /out/last.png ]; do sleep .2; done; fi
coredumpctl --no-pager 2>&1 | tail -2; echo done
