while ! pgrep -x Terminal >/dev/null; do sleep .2; done
[ "$(uname -n)" = argon-vm ] || exit 1
setpriv --reuid=1000 --regid=1000 --clear-groups bash -c '
mkdir -p /home/tester/Pictures
cp "/argon/System/Library/Desktop Pictures/Lagoon.jpg" "/home/tester/Pictures/Mountain Lake.jpg"
cp "/argon/System/Library/Desktop Pictures/Dusk.jpg" "/home/tester/Pictures/Evening.jpg"
'
sleep 4
echo done
