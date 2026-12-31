# the login screen of a tablet without its keyboard: the password comes from the on-screen one
while ! pgrep -x loginwindow > /dev/null; do sleep .2; done; sleep 4; touch /out/look.want
for i in $(seq 50); do [ -e /out/look.png ] && break; sleep .1; done
# the mouse has not moved yet, which would repaint what was left out: keys at the bottom, the password field above them
python3 - <<'P'
from PIL import Image
p = Image.open('/out/look.png').convert('RGB'); keys = sum(p.getpixel((x, 1070)) [2] < 90 for x in range(20, 1900, 20))
print('PASS' if keys > 85 else 'FAIL', 'the keyboard is there by itself', keys)
P
touch /out/ready
for i in $(seq 100); do pgrep -x Finder > /dev/null && break; sleep .2; done
pgrep -x Finder > /dev/null && echo 'PASS logged in with the on-screen keyboard' || echo 'FAIL no desktop'
sleep 4; pgrep -a argonix-tablet; cat /tmp/login-logs/argonix-tablet.log; echo done
