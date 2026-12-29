#!/bin/bash
# Write the commits on build/src's argon-linux branch back to patches/.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd)
rm -f "$top"/patches/*.patch
git -C "$top/build/src" format-patch -q --no-signature --zero-commit -o "$top/patches" "$(cat "$top/upstream/PIN")"
ls "$top/patches"
