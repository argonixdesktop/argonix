# opens KWrite on X11, then freezes it and Terminal. Runs beside the session with run.py --file
( while ! pgrep -x Dock >/dev/null; do sleep .2; done; sleep 3
W=$(cd /run/user/1000; ls -d wayland-? | head -1)
HOME=/home/user XDG_RUNTIME_DIR=/run/user/1000 QT_QPA_PLATFORM=xcb DISPLAY=:0 setsid setpriv --reuid 1000 --regid 1000 --clear-groups kwrite >/out/kwrite.log 2>&1 &
sleep 7; pkill -STOP -x Terminal; pkill -STOP -x kwrite; sleep .5
while sleep 1; do echo "$(cut -d. -f1 /proc/uptime) $(ps -eo stat,comm | grep -E 'Terminal|kwrite|Calculator' | tr -s ' ' | tr '\n' ';')"; done > /out/ps.txt ) &
