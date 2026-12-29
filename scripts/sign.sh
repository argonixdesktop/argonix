#!/bin/bash
# Signs the packages in FOLDER that have no signature yet, and the repository argon in it if there is one.
# usage: sign.sh FOLDER, or sign.sh keyring: only build/keyring, the public keys that go into the package argonix-keyring
# The key is in ARGONIX_SIGNING, ~/argonix/signing if not said. It never goes into this repository or a package: whoever has
# it can make updates that every Argonix takes. Each computer that makes packages has a key of its own, packaging/keyring holds the
# public halves of all. Without one of them a key is made for this folder
set -euo pipefail
top=$(cd "$(dirname "$0")/.." && pwd); [ "$1" = keyring ] || cd "$1"
export GNUPGHOME=${ARGONIX_SIGNING:-$HOME/argonix/signing}
key=; while IFS=: read -r k _; do ! gpg --list-secret-keys "$k" > /dev/null 2>&1 || { key=$k; break; }; done < "$top/packaging/keyring/argonix-trusted"
ring=$top/build/keyring; mkdir -p "$ring"
if [ -n "$key" ]; then
    cp "$top"/packaging/keyring/argonix{.gpg,-trusted} "$ring/"
else
    # somebody else's build: a key of its own, in build/signing. The systems made from it trust it beside Argonix's
    export GNUPGHOME=$top/build/signing; mkdir -p -m 700 "$GNUPGHOME"
    [ -n "$(gpg --list-secret-keys --with-colons 2> /dev/null)" ] || gpg --batch --quiet --passphrase '' --quick-generate-key 'Argonix, built locally <packages@localhost>' ed25519 sign never
    own=$(gpg --list-secret-keys --with-colons | awk -F: '$1 == "fpr" { print $10; exit }')
    { cat "$top/packaging/keyring/argonix-trusted"; echo "$own:4:"; } > "$ring/argonix-trusted"
    { cat "$top/packaging/keyring/argonix.gpg"; gpg --export "$own"; } > "$ring/argonix.gpg"; key=$own
fi
[ -n "$1" ] && [ "$1" != keyring ] || exit 0
for p in *.pkg.tar.zst; do
    [ "$p.sig" -nt "$p" ] || gpg --batch --yes --quiet --local-user "$key" --detach-sign "$p"
done
[ ! -f argon.db.tar.zst ] || repo-add -q --sign --key "$key" argon.db.tar.zst ./*.pkg.tar.zst
