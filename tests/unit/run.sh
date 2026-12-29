#!/bin/sh
# builds and runs the unit tests against the staged libraries, prints PASS or FAIL for each
top=$(cd "$(dirname "$0")/../.." && pwd); rc=0
exec 3>&1
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
# the flags the build itself uses for Objective-C
base=$(sed -n 's/^base = //p' "$top/build/build.ninja")
svgflags=$("$top/scripts/env.sh" pkg-config --cflags librsvg-2.0) || exit 1
for t in "$top"/tests/unit/*.[cm]; do
    n=$(basename "${t%.*}"); mkdir -p "$out/$n"
    if "$top/scripts/env.sh" sh -c "clang -x objective-c $base $svgflags -w -I$top/build/src/linux/desktop-apps -I$top/build/src/linux/gpu -c $t -o $out/$n/t.o" && "$top/scripts/env.sh" clang -o "$out/$n/t" "$out/$n/t.o" \
        -L"$top/build/stage/lib" -L"$top/build/stage/objc/lib" -Wl,--no-as-needed -lAppKit -lCoreGraphics -lFoundation -lCoreFoundation -largonobjc -lobjc -ldispatch -lBlocksRuntime -lpng -lm -Wl,-rpath-link,"$top/build/stage/lib" &&
       XDG_RUNTIME_DIR="$out/$n" LD_LIBRARY_PATH="$top/build/stage/lib:$top/build/deps/usr/lib" "$out/$n/t"
    then echo "PASS $n" >&3; else echo "FAIL $n" >&3; rc=1; fi
done
exit $rc
