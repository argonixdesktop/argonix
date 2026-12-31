# no switch and no touchpad on a computer whose keyboard comes off, and the picture as it is on the panel
python3 - <<'P'
import subprocess, sys, time
sys.path.insert(0, '/out'); import motion
while subprocess.call(['pgrep', '-x', 'Terminal'], stdout=subprocess.DEVNULL): time.sleep(.2)
motion.start(); time.sleep(5); motion.say('right-up'); time.sleep(2); open('/out/left', 'w').close()
time.sleep(3); motion.say('left-up'); time.sleep(2); open('/out/right', 'w').close(); time.sleep(2)
P
echo done
