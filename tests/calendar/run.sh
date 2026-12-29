#!/bin/bash
# The calendar service against a server with sync-collection and one without, both at once. run.sh [MAILD]
here=$(cd "$(dirname "$0")" && pwd); maild=${1:-$here/../../build/src/linux/mail/argonix-maild}; o=$here/../../build/run; mkdir -p "$o"; bad=0
for k in sync plain; do timeout 80 python3 "$here/service.py" "$maild" "$o/calendar-$k" $k < /dev/null > "$o/calendar-$k.log" 2>&1 & done; wait
for k in sync plain; do echo "-- $k: $(grep -c ^PASS "$o/calendar-$k.log") passed"; grep -v ^PASS "$o/calendar-$k.log"; tail -1 "$o/calendar-$k.log" | grep -q '^ALL PASS' || bad=1; done; exit $bad
