#!/bin/bash
# the walk behind the search of Files: what it finds, what it leaves out, that it stops. Runs on any machine, takes a second
set -e
top=$(cd "$(dirname "$0")/../.." && pwd); t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
cat > "$t/w.c" <<'C'
#include "filewalk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static atomic_bool stop;
static int left = 1 << 30;
static const char *asked;
static bool odd(void *d, const char *n) { return strcmp(asked, "resume") == 0 && strstr(n, "sum"); }
static bool found(void *d, const char *f, const char *n, bool dir) { printf("%s%s/%s\n", dir ? "d " : "f ", f, n); return --left > 0; }
static void done(void *d) {}
int main(int c, char **v) {
	const char *words[8]; filewalk w = { .words = words, .ascii = true, .stop = &stop, .matches = odd, .found = found, .folder_done = done };
	left = atoi(v[2]) ? atoi(v[2]) : left; atomic_store(&stop, atoi(v[3]));
	for (int i = 4; i < c; i++) words[w.word_count++] = v[i];
	asked = v[4];
	filewalk_run(&w, v[1]); return 0; }
C
gcc -fsanitize=address,undefined -g -D_GNU_SOURCE -I"$top/build/src/linux/finder" "$t/w.c" "$top/build/src/linux/finder/filewalk.c" -o "$t/w"
h=$t/h; mkdir -p "$h/a/b/c" "$h/.hid" "$h/X.app/in" "$h/shut"; ln -s "$h" "$h/a/loop"
touch "$h/one bill" "$h/a/b/c/BILL two" "$h/.hid/bill" "$h/.bill" "$h/X.app/in/bill" "$h/shut/bill" "$h/a/Résumé"; chmod 0 "$h/shut"
is() { [ "$2" = "$3" ] && echo "PASS: $1" || { echo "FAIL: $1"; echo "$2"; bad=1; }; }
w() { "$t/w" "$h" "$@" | sed "s|$h||"; }
is "nearest first, any capitals, nothing hidden or in an app, links not followed" "$(w 0 0 bill)" $'f /one bill\nf /a/b/c/BILL two'
is "every word" "$(w 0 0 two bill)" "f /a/b/c/BILL two"
is "accents are asked about" "$(w 0 0 resume)" "f /a/Résumé"
is "a folder" "$(w 0 0 x.app)" "d /X.app"
is "ends when told" "$(w 1 0 bill)" "f /one bill"
is "stopped" "$(w 0 1 bill)" ""
chmod 700 "$h/shut"; exit ${bad:-0}
