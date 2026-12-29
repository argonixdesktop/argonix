# a scale, a turn and a place for each of two displays, one switched off, the setup file. Read root.log and the pictures
shot() { rm -f /out/$1.png; touch /out/$1.want; for i in $(seq 60); do [ -e /out/$1.png ] && break; sleep .1; done; python3 -c "import struct; print('  picture $1', *struct.unpack('>II', open('/out/$1.png','rb').read(24)[16:]))"; }
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 5
p=$(pgrep -x Terminal); export $(tr '\0' '\n' < /proc/$p/environ | grep -E '^(WAYLAND_DISPLAY|XDG_RUNTIME_DIR|HOME|DISPLAY)=')
u() { setpriv --reuid=$(stat -c %u /proc/$p) --regid=$(stat -c %g /proc/$p) --clear-groups env LD_LIBRARY_PATH= "$@"; }
d() { echo "> $*"; u /argon/bin/argon-displays "$@" 2>&1; echo "  exit $?"; }
d; shot start
d Virtual-1 scale 1.35; sleep 1.5; d; shot s135
d Virtual-1 scale 2; sleep 1.5; d; shot s2
d Virtual-1 scale 1.25 turn 90 , Virtual-2 at 864,0 scale 1; sleep 1.5; d; shot turned
d Virtual-1 scale 1 turn 0 at 0,0 , Virtual-2 at -1920,200; sleep 1.5; d; shot left
d Virtual-2 off; sleep 1.5; d; shot off
d try 2 Virtual-1 scale 3; sleep 1.5; d; shot reverted
d Virtual-1 scale 3; d; d Virtual-1 off
d Virtual-1 at 1920,0 , Virtual-2 on at 0,0; sleep 1.5; d; shot othermain
cat $HOME/.config/argon/displays; pkill -0 grim; true
pgrep -l 'neuswc|Dock|MenuBar|Terminal'
echo done
