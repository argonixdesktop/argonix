say() { if eval "$2"; then echo "PASS: $1"; else echo "FAIL: $1"; fi; }
seen() { while [ ! -e "/out/$1.png" ]; do sleep .2; done; }
C=/home/tester/.config; L=/var/lib/argonix-look
if [ $case = login ]; then
    while ! pgrep -x loginwindow > /dev/null; do sleep .2; done; sleep 2
    # as Settings leaves it. The login screen comes again
    mkdir -p $L; chmod 1777 $L; touch $L/1000.keyboard; pkill -x neuswc; sleep 6; touch /out/ready
    for i in $(seq 150); do pgrep -x Finder > /dev/null && break; sleep .2; done
    say 'logged in with it' 'pgrep -x Finder > /dev/null'; seen after; echo done; exit
fi
mkdir -p $L; chmod 1777 $L
while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 4; touch /out/ready; seen on; sleep .5
case $case in
type) say 'marked for the next login' '[ -e $C/argonix/screen-keyboard ] && [ -e $L/1000.keyboard ]'; say 'one of it runs' '[ "$(pgrep -cx argonix-tablet)" = 1 ]'
    seen typed; say 'typed with the mouse' '[ -e /tmp/typed ]'; seen checked; say 'the marks are gone' '[ ! -e $C/argonix/screen-keyboard ] && [ ! -e $L/1000.keyboard ]' ;;
again) seen restart; pkill -9 -x neuswc; sleep 8; say 'one of it runs again' '[ "$(pgrep -cx argonix-tablet)" = 1 ]'; touch /out/back; seen after ;;
tablet) say 'a click does not change it' '[ ! -e $C/argonix/screen-keyboard ] && ! grep -rqs virtualKeyboardOnOff $C'
    cp $C/com.apple.universalaccess.plist /tmp/ 2> /dev/null
    printf '<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n<plist version="1.0"><dict><key>virtualKeyboardOnOff</key><true/><key>stickyKey</key><true/></dict></plist>\n' > $C/com.apple.universalaccess.plist; chown tester: $C/com.apple.universalaccess.plist
    seen restart; pkill -9 -x neuswc; sleep 8; touch /out/back; seen after ;;
esac
ls $C | tr '\n' ' '; echo; echo done
