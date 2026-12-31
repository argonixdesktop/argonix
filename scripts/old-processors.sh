#!/bin/bash
# Nothing in build/stage may need more than any x86_64 processor has. A virtual machine does not notice, the real processor
# under it runs the instruction all the same. Wide registers are let through in the Rust programs only: memchr, aho-corasick, simdutf8 and std ask the processor first.
# The libraries in glibc-hwcaps are left out, the loader takes them only where the processor has it all.
# tzcnt is not looked for, older ones take it for bsf, which is what the compiler means
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); cd "$top/build/stage"
one() {
    [ "$(head -c4 "$1" | tr -d '\0')" = $'\x7fELF' ] || exit 0
    wide='|%ymm|%zmm'; [[ ! $1 =~ (bin/argonix-(android|archive|assistant|bridge|disks?|feedback|history|maild|share|sharing|update)|MacOS/Mail)$ ]] || wide=
    objdump -d --no-show-raw-insn "$1" | awk -v f="$1" -v w="\\\\<(shlx|shrx|sarx|rorx|mulx|andn|bextr|pdep|pext|lzcnt|movbe|vfn?m(add|sub)[0-9a-z]*)\\\\>$wide" \
        '/^[0-9a-f]+ </ { n = $2; next } $0 ~ w && !(n in seen) { seen[n] = 1; print "needs a newer processor: " f " " n; bad = 1 } END { exit bad }'
}
export -f one
find . -path ./lib/glibc-hwcaps -prune -o -type f -size +4k -print0 | xargs -0 -P 8 -n 1 bash -c 'one "$1"' _ || exit 1
echo "every x86_64 processor runs this"
