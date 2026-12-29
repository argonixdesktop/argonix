#!/bin/bash
# Fetch the pinned upstream sources into upstream/.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); cd "$top/upstream"
get() { # directory url revision
    [ -d "$1" ] || git clone -q --filter=blob:none --no-checkout "$2" "$1"
    git -C "$1" cat-file -e "$3^{commit}" 2>/dev/null || git -C "$1" fetch -q origin "$3"
    [ -n "${4:-}" ] || git -C "$1" checkout -q "$3"
}
get PureDarwin https://github.com/PureDarwin/PureDarwin.git 00839fa22e8792286fcd843dae7e1622a54d9ea3 keep
get libobjc2 https://github.com/gnustep/libobjc2 dd9128adfe983c31f9ebd8242717b4352d741fbf
get lzfse https://github.com/lzfse/lzfse 88e2d2788b4021d0b2eb9fe2d97352ae9190f128
