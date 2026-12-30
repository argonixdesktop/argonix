# finds a scanner and scans with it, by the helper and in the window. The scanner is imitated, scanner.py. Runs as root beside the session: run.sh OUTDIR
b=/argon/bin; ok() { echo "PASS: $1"; }; no() { echo "FAIL: $1"; }; want() { if eval "$2" > /tmp/o 2>&1; then ok "$1"; else no "$1"; head -c 900 /tmp/o; fi; }
mkdir -p /tmp/s; for p in /out/*.pkg.tar.zst; do bsdtar -xf $p -C /tmp/s; done
mkdir -p /tmp/up /tmp/wk; mount -t overlay overlay -o lowerdir=/tmp/s/usr:/usr /usr 2>&1; cp -r /tmp/s/etc/sane.d /etc/; ldconfig 2> /dev/null
mkdir -p /home/tester/.config /home/tester/Documents; python3 -I -c "import plistlib; plistlib.dump({'OpenPane': 'printers'}, open('/home/tester/.config/org.puredarwin.Settings.plist', 'wb'))"; chown -R tester: /home/tester/.config /home/tester/Documents
echo "127.0.0.1 $(cat /proc/sys/kernel/hostname).local" >> /etc/hosts; ip link set lo up; systemctl start dbus avahi-daemon 2>&1 | head -5
# a page with a dark band across its top, to see that it is the right way up
python3 -I -c "
w,h=850,1100; o=open('/tmp/page.ppm','wb'); o.write(b'P6 %d %d 255\n'%(w,h))
for y in range(h): o.write((bytes((40,90,200)) if 60<y<200 else bytes((250,250,245)))*w)"; cjpeg -outfile /tmp/page.jpg /tmp/page.ppm
echo 0 > /tmp/feeder; python3 -I /out/scanner.py > /tmp/scanner.log 2>&1 &
avahi-publish -s "Example Scanner" _uscan._tcp 8099 txtvers=1 rs=eSCL "ty=Example Scanner" pdl=image/jpeg cs=color,grayscale is=platen,adf > /dev/null 2>&1 & sleep 2
if [ -e /out/choices ]; then
    # every choice in the window is another one than it starts with, and the page has words
    cp /out/page.jpg /tmp/page.jpg; echo 1 > /tmp/feeder; mkdir -p /home/tester/Desktop; chown tester: /home/tester/Desktop; touch /out/near
    f=/home/tester/Desktop; for i in $(seq 250); do ls $f/*.pdf > /dev/null 2>&1 && break; sleep .3; done; sleep 1; f=$(ls $f/*.pdf | head -1)
    want "it is saved in the folder that was chosen" "[ -s '$f' ]"; grep -o '<[a-z]*:\(InputSource\|ColorMode\|XResolution\|Height\)>[^<]*' /tmp/asked
    want "from the feeder" "grep -q 'InputSource>Feeder' /tmp/asked"; want "black and white" "grep -q 'ColorMode>Grayscale8' /tmp/asked"; want "in the best quality" "grep -q 'XResolution>\(300\|600\)' /tmp/asked"
    want "on A4" "grep -q 'Height>350[0-9]' /tmp/asked"; want "and its words can be searched" "pdftotext '$f' - | grep -q 'thank you for your order'"; echo done; exit
fi
"$b/argonix-scan" list; echo
want "it is found" "$b/argonix-scan list | grep -q 'Example Scanner'"
a=http://127.0.0.1:8099/eSCL/; d=/tmp/job; mkdir -p $d; "$b/argonix-scan" about $a; echo
want "it says what it can do" "$b/argonix-scan about https://127.0.0.1:1/eSCL/ $a | grep -q '\"glass\":\"Flatbed\",\"feeder\":\"ADF\"'"
want "a page from the glass" "$b/argonix-scan scan $d $a Flatbed Color 100 215.9 279.4 one && [ -s $d/page-001.jpg ] && [ ! -e $d/page-002.jpg ]"
want "an empty feeder is told" "! $b/argonix-scan scan $d $a ADF Gray 100 - - all; grep -qi 'out of documents' /tmp/o || $b/argonix-scan scan $d $a ADF Gray 100 - - all 2>&1 | grep -qi 'out of documents'"
echo 3 > /tmp/feeder; want "three from the feeder, after the one there is" "$b/argonix-scan scan $d $a ADF Gray 100 - - all; [ -s $d/page-004.jpg ] && [ ! -e $d/page-005.jpg ]"
want "a page is turned" "$b/argonix-scan turn $d/page-002.jpg && djpeg $d/page-002.jpg | head -c 15 | grep -aq '^11[0-9][0-9] 850'"
want "and made small" "$b/argonix-scan preview $d/page-001.jpg 300 $d/small.jpg && djpeg $d/small.jpg | head -c 15 | grep -aq '^213 275'"
want "a document of four pages" "$b/argonix-scan save pdf 100 /tmp Test $d/page-00?.jpg && gs -q -dNODISPLAY -dNOSAFER -c '(/tmp/Test.pdf) (r) file runpdfbegin pdfpagecount = quit' | grep -qx 4"
touch /out/near
# then the window: Scan, Scan Next Page, Save
for i in $(seq 200); do [ -n "$(ls /home/tester/Documents)" ] && break; sleep .3; done; sleep 1
f=$(ls /home/tester/Documents/*.pdf 2> /dev/null | head -1); ls -la /home/tester/Documents
want "the window saved a document of two pages" "gs -q -dNODISPLAY -dNOSAFER -c '($f) (r) file runpdfbegin pdfpagecount = quit' | grep -qx 2"
want "that belongs to the person alone" "[ \"\$(stat -c '%U %a' '$f')\" = 'tester 600' ]"
touch /out/saved; while [ ! -e /out/closed.png ]; do sleep .3; done; sleep 1
want "nothing is left behind" "[ -z \"\$(ls -d /home/tester/.cache/argonix/scan-* /run/user/*/argonix-scan-* 2> /dev/null)\" ]"
echo done
