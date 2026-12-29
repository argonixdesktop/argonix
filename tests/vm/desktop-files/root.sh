h=/home/tester; mkdir -p $h/Desktop $h/Downloads $h/.local/share/applications $h/bin
printf '#!/bin/sh\necho "$0 $@ $(date +%%T)" >> /out/ran.txt\n' > /home/tester/bin/hello; chmod 755 $h/bin/hello
printf '[Desktop Entry]\nType=Application\nName=BeamNG.drive\nExec=/home/tester/bin/hello game\nIcon=steam\nTerminal=false\n' > $h/.local/share/applications/BeamNG.drive.desktop
printf '[Desktop Entry]\nType=Application\nName=My Shortcut\nExec=/home/tester/bin/hello trusted\nIcon=google-chrome\n' > $h/Desktop/mine.desktop; chmod 755 $h/Desktop/mine.desktop
printf '[Desktop Entry]\nType=Application\nName=Invoice.pdf\nExec=/home/tester/bin/hello download\nIcon=steam\n' > $h/Desktop/new.desktop
printf 'not an entry\n' > $h/Desktop/broken.desktop
printf '[Desktop Entry]\nType=Link\nName=A Link\nURL=https://example.org/\nIcon=steam\n' > $h/Desktop/link.desktop; chmod 755 $h/Desktop/link.desktop
printf '#!/bin/sh\necho "xdg-open $@" >> /out/ran.txt\n' > /usr/bin/xdg-open.new; chmod 755 /usr/bin/xdg-open.new; mv /usr/bin/xdg-open.new /usr/bin/xdg-open
chown -R tester:tester $h
while sleep 1; do date +%T; ls -l $h/Desktop $h/.local/share/applications $h/.Trash /usr/share/applications/steam.desktop; cat /out/ran.txt 2>/dev/null; done
