#!/bin/bash
# Gives what is in build/packages to every Argonix: the branch updates on GitHub, where argonix-update looks. It has one commit at a time.
# usage: publish.sh [try]      try: only makes the commit, refs/publish/updates, and sends nothing
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); cd "$top"; from=$top/build/packages
stop() { echo "publish.sh: $*" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] || stop "there are changes that are not committed"
head=$(git rev-parse --short HEAD); p=$(ls "$from"/argonix-[0-9]*.pkg.tar.zst); [[ $p == *".g$head-"* ]] || stop "the packages are not of $head, run scripts/package.sh"
# every update shows people around in it
n=${p##*.r}; n=${n%%.*}; grep -q "\"version\": $n," linux/whatsnew/whats-new.json || stop "linux/whatsnew/whats-new.json says nothing about r$n"
git fetch -q origin main; [ "$(git rev-parse HEAD)" = "$(git rev-parse FETCH_HEAD)" ] || stop "main on GitHub is not $head"
# only what Argonix's own key signed, not a key made for this folder
ring=$(mktemp -d); index=$(mktemp -u); trap 'rm -rf "$ring" "$index"' EXIT
gpg --homedir "$ring" --batch --quiet --import packaging/keyring/argonix.gpg
for f in "$from"/*.pkg.tar.zst "$from"/argon.{db,files}.tar.zst; do gpg --homedir "$ring" --batch --quiet --trust-model always --verify "$f.sig" "$f" 2> /dev/null || stop "$(basename "$f") has no good signature"; done
export GIT_INDEX_FILE=$index
add() { git update-index --add --cacheinfo "100644,$(git hash-object -w --no-filters "$1"),$2"; }
for f in "$from"/*.pkg.tar.zst; do add "$f" "$(basename "$f")"; add "$f.sig" "$(basename "$f").sig"; done
# links do not work on the web
for n in db files; do add "$from/argon.$n.tar.zst" "argon.$n"; add "$from/argon.$n.tar.zst.sig" "argon.$n.sig"; done
commit=$(git -c user.name=Argonix -c user.email=argonix@localhost commit-tree "$(git write-tree)" -m "$(basename "$p" -1-x86_64.pkg.tar.zst)")
git update-ref refs/publish/updates "$commit"; git ls-tree -l "$commit" | awk '{ print $4, $5 }'
[ "${1:-}" != try ] || exit 0
git push -q --force origin "$commit:refs/heads/updates"; echo "published: $(git log -1 --format=%s "$commit")"
