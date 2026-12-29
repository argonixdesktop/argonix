#!/bin/sh
# The Dock's wave: the pointer keeps its icon, neighbours grow less, nothing overlaps, and it is smooth
top=$(cd "$(dirname "$0")/../.." && pwd); t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
cat > "$t/w.c" <<'E'
#include <stdio.h>
#include <stdlib.h>
#include "DockWave.h"
#define CHECK(what, ok) do { if (!(ok)) { printf("FAIL %s at pointer %.1f\n", what, p); return 1; } } while (0)
int main(void)
{
	enum { N = 9 };
	double last[N] = { 0 }, p, right, left;
	for (p = 0; p <= 54 * N - 6; p += .5) {
		dock_wave_tile t[N];
		int at = -1;
		for (int i = 0; i < N; i++)
			t[i] = (dock_wave_tile){ .x = 54 * i, .width = 48, .grows = i != 6 };
		left = dock_wave(t, N, p, 48, 96, 2.5, 1, &right);
		for (int i = 0; i < N; i++) {
			if (p >= t[i].x && p <= t[i].x + 48) at = i;
			CHECK("a size out of range", t[i].size >= 48 && t[i].size <= 96);
			CHECK("icons keep their gap", !i || fabs(t[i].to_x - t[i-1].to_x - t[i-1].size - 6) < 1e-6);
			CHECK("no jumps", p == 0 || fabs(t[i].size - last[i]) < 1);
			last[i] = t[i].size;
		}
		CHECK("the separator stays", t[6].size == 48);
		CHECK("the pointer keeps its icon", at < 0 || (t[at].to_x <= p + 1e-6 && t[at].to_x + t[at].size >= p - 1e-6));
		CHECK("the ends", fabs(t[0].to_x + left) < 1e-6 && fabs(t[N-1].to_x + t[N-1].size - (54 * N - 6) - right) < 1e-6);
		for (int i = at; at >= 0 && at != 6 && i > 0 && i != 7; i--) CHECK("neighbours are smaller", t[i-1].size <= t[i].size + 24);
	}
	dock_wave_tile t[1] = { { .x = 0, .width = 48, .grows = true } };
	p = 24; dock_wave(t, 1, 24, 48, 96, 2.5, 0, &right);
	CHECK("nothing at rest", t[0].size == 48 && t[0].to_x == 0);
	dock_wave(t, 1, 24, 48, 96, 2.5, 1, &right);
	CHECK("full size right under the pointer", fabs(t[0].size - 96) < 1e-6);
	puts("PASS dock wave");
	return 0;
}
E
gcc -fsanitize=address,undefined -g -D_GNU_SOURCE -I"$top/build/src/linux/dock" "$t/w.c" -o "$t/w" -lm && "$t/w"
