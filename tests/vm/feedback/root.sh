# See run.sh
h=/home/tester; F=/usr/lib/argonix/bin/argonix-feedback; mount --bind /argon/bin /usr/lib/argonix/bin
check() { for i in $(seq 40); do eval "$2" && { echo "PASS: $1"; return; }; sleep .2; done; echo "FAIL: $1"; }
while ! pgrep -u tester -x Dock > /dev/null; do sleep .1; done; sleep 2
P=$(pgrep -u tester -x Dock | head -1); mapfile -d '' -t v < /proc/$P/environ
as() { (cd $h; runuser -u tester -- env -i "${v[@]}" "$@"); }
mkdir -p /etc/argonix; python3 -I /out/github.py & touch /out/ready; sleep 3
check 'without a helper it is a page to open' 'echo "the dock & more" | as $F send idea | grep -q "^https://github.com/argonixdesktop/argonix/issues/new?title=the%20dock%20%26%20more&body="'
check 'nothing empty is sent' '! echo "  " | as $F send idea 2> /dev/null'
touch /etc/argonix/feedback-helper
as /argon/Applications/Utilities/Feedback.app/Contents/MacOS/Feedback >> /out/app.log 2>&1 & sleep 1; touch /out/open; sleep 4; touch /out/send
D=$h/.local/share/argonix; check 'Send keeps it' '[ $(ls $D/feedback/*.json | wc -l) = 1 ] && grep -q "dock is gone" $D/feedback/*.json'
check 'only its person can read it' '[ $(stat -c %a $D/feedback) = 700 ] && [ $(stat -c %a $D/feedback/*.json) = 600 ]'
# it reports by itself
T=/etc/argonix/feedback-token; post() { as env ARGONIX_FEEDBACK_TEST=http://127.0.0.1:8099/ $F post "$@"; }
token() { echo "$1" > $T; chown tester $T; chmod 600 $T; }
check 'without a token it says so' 'post 2>&1 | grep -q "no token"'
token wrong; check 'a wrong token is said, and the message waits' 'post 2>&1 | grep -q "Bad credentials" && [ ! -e $D/feedback/*.done ]'; : > /tmp/issues
# hangs and crashes of the last day. The log's folder belongs to nobody else in this machine
chmod -R a+rX /run/log/journal
hang() { echo '<3>radeon 0000:01:00.0: ring 0 stalled for more than 10083msec by 10.1.2.3 f0:7b:65:00:58:77' > /dev/kmsg; }
hang; hang; cp /usr/bin/sleep /tmp/crasher; as sh -c 'ulimit -c unlimited; /tmp/crasher 60 & sleep .3; kill -SEGV $!; wait' 2> /dev/null; sleep 4
token test_token; post --now; check 'the message is on GitHub' 'grep "\"title\": \"dock is gone\"" /tmp/issues | grep -q "\"bug\""'
check 'and the computer knows the number' 'grep -qx "[0-9]*" $D/feedback/*.done'
check 'a hang of the graphics chip is reported, once' '[ $(grep -c "\"title\": \"The graphics chip hung\"" /tmp/issues) = 1 ] && grep -q "2 messages in the log" /tmp/issues'
check 'a program that crashed is reported' 'grep -q "\"title\": \"crasher crashed\"" /tmp/issues'
check 'no addresses are in it' 'grep -q "(address)" /tmp/issues && ! grep -qE "10\.1\.2\.3|f0:7b:65" /tmp/issues'
n=$(wc -l < /tmp/issues); post; post --now; check 'nothing is told twice' '[ $(wc -l < /tmp/issues) = $n ]'
sleep 1; hang; sleep 2; post --now; check 'the same again is a comment' 'tail -1 /tmp/issues | grep -q "^/repos/argonixdesktop/argonix/issues/[0-9]*/comments .*Again: "'
hang; sleep 2; n=$(wc -l < /tmp/issues); post; check 'without --now it looks once a day' '[ $(wc -l < /tmp/issues) = $n ]'
check 'no name of person or computer is in it' '! grep -qi "tester\|$(uname -n)" /tmp/issues'
cat /tmp/issues; touch /out/collected; as /argon/Applications/Utilities/Feedback.app/Contents/MacOS/Feedback & sleep 4; cat /out/app.log; echo done
