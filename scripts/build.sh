#!/bin/bash
# Configure and build everything; prints errors grouped by message, full log in build/ninja.log.
top=$(cd "$(dirname "$0")/.." && pwd); log=$top/build/ninja.log
"$top/scripts/env.sh" python3 "$top/scripts/configure.py" 2>&1 | grep -v 'since version\|^$'
"$top/scripts/env.sh" ninja -C "$top/build" -j"${JOBS:-14}" -k0 "$@" > "$log" 2>&1; rc=$?
# the libraries again for newer processors, see configure.py
[ $rc -ne 0 ] || [ $# -gt 0 ] || { mkdir -p "$top/build/v3"; "$top/scripts/env.sh" python3 "$top/scripts/configure.py" fast > /dev/null && "$top/scripts/env.sh" ninja -C "$top/build/v3" -j"${JOBS:-14}" -k0 libraries >> "$log" 2>&1; rc=$?; }
echo "exit $rc, failed: $(grep -c '^FAILED' "$log")"
[ $rc -eq 0 ] || { grep -aE 'error: |undefined reference|undefined symbol|cannot find|ERROR:' "$log" |
    sed -E "s#$top/build/(v3/)?(src/)?##; s#src/Frameworks/##" | sed -E 's#^([^:]+):([0-9]+):[0-9:]* #\1:\2\t#' |
    awk -F'\t' '{m=$2?$2:$0; if(!n[m]++){o[++k]=m; w[m]=$1}} END{for(i=1;i<=k;i++) printf "%4d  %s   [%s]\n", n[o[i]], substr(o[i],1,170), w[o[i]]}' |
    sort -rn | head -"${LINES_MAX:-60}"; }
[ $rc -eq 0 ] || exit $rc
"$top/scripts/rust.sh" > "$top/build/rust.log" 2>&1 || { rc=$?; echo "rust.sh failed"; grep -A12 '^error' "$top/build/rust.log" | head -60; tail -3 "$top/build/rust.log"; }
exit $rc
