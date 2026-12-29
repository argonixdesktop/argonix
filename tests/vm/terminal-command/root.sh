# desktop entries with Terminal=true: one that stays, one that prints and ends, one whose program is not there
h=/home/tester; mkdir -p $h/Desktop "$h/work dir"
entry() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=%s\nPath=/home/tester/work dir\nTerminal=true\n' "$2" "$3" > $h/Desktop/$1.desktop; chmod 755 $h/Desktop/$1.desktop; }
entry a Stays 'sh -c "echo in \\$PWD on \\$(tty) with \\$TERM; echo args: \\$0 \\$1; read x; echo got \\$x > /out/got.txt; sleep 3" "two words" next'
entry b Prints 'echo "hello from a shortcut"'
entry c Missing 'no-such-program --flag'
chown -R tester:tester $h
while sleep 1; do date +%T; ps -u tester -o args | grep '[T]erminal -e'; cat /out/got.txt 2>/dev/null; done
