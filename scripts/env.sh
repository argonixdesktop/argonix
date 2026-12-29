#!/bin/bash
# Run a command with build/deps overlaid read-only on /usr. The host's /usr is never written.
top=$(cd "$(dirname "$0")/.." && pwd)
export CCACHE_DIR=$top/build/ccache CCACHE_BASEDIR=$top
exec bwrap --dev-bind / / --overlay-src /usr --overlay-src "$top/build/deps/usr" --ro-overlay /usr \
    --die-with-parent -- "$@"
