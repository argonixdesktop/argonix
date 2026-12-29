#!/bin/bash
# Create build/src: a sparse worktree of the pinned upstream with patches/ applied as commits.
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); up=$top/upstream/PureDarwin; src=$top/build/src
pin=$(cat "$top/upstream/PIN")
[ -e "$src" ] && { echo "$src exists; remove it with: git -C $up worktree remove $src" >&2; exit 1; }
git -C "$up" worktree add -q --no-checkout -B argon-linux "$src" "$pin"
git -C "$src" sparse-checkout set linux nix src/Frameworks src/Libraries src/ThirdParty/neuswc src/ThirdParty/neuwld src/Userspace
git -C "$src" checkout -q argon-linux
shopt -s nullglob; p=("$top"/patches/*.patch)
[ ${#p[@]} -eq 0 ] || git -C "$src" -c user.name=Argon-Linux -c user.email=argon-linux@localhost am -q "${p[@]}"
echo "prepared $src at $pin with ${#p[@]} patches"
