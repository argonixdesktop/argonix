#!/bin/sh
# The monitor's readings of this computer, checked against the kernel's own numbers. A busy loop must show as one core
top=$(cd "$(dirname "$0")/../.." && pwd); t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
cat > "$t/m.c" <<'C'
#include "sysstat.h"
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#define CHECK(what, ok) do { if (!(ok)) { printf("FAIL %s\n", what); failed = 1; } } while (0)
int main(void)
{
	struct ss *s = ss_new();
	int failed = 0;
	pid_t busy = fork();
	if (busy == 0) for (;;) ;
	ss_snapshot_free(ss_take(s));
	sleep(2);
	struct timespec a, b;
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &a);
	struct ss_snapshot *n = ss_take(s);
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &b);
	kill(busy, SIGKILL);
	printf("%s: %.0f%% of %d cores, %.0f MHz, %.0f C, load %.2f, %d processes, %d threads\n", n->cpu.name, n->cpu.total * 100, n->cpu.cores, n->cpu.mhz, n->cpu.celsius, n->cpu.load[0], n->cpu.processes, n->cpu.threads);
	printf("memory: %.1f of %.1f GB used, cache %.1f, free %.1f, swap %.1f of %.1f\n", n->memory.used / 1e9, n->memory.total / 1e9, n->memory.cache / 1e9, n->memory.free / 1e9, n->memory.swap_used / 1e9, n->memory.swap_total / 1e9);
	printf("down %.0f up %.0f read %.0f written %.0f B/s\n", n->down, n->up, n->read, n->written);
	for (int i = 0; i < n->gpus; i++)
		printf("gpu %s (%s %s): asleep %d usage %d %.0f%% own %d memory %d %.2f/%.2f GB %.0f C %.1f W %.0f MHz\n", n->gpu[i].name, n->gpu[i].driver, n->gpu[i].pci, n->gpu[i].asleep, n->gpu[i].has_usage, n->gpu[i].usage * 100, n->gpu[i].own_only, n->gpu[i].has_memory, n->gpu[i].memory_used / 1e9, n->gpu[i].memory_total / 1e9, n->gpu[i].celsius, n->gpu[i].watts, n->gpu[i].mhz);
	double one = 0, gpu = 0;
	for (int i = 0; i < n->count; i++) {
		if (n->process[i].pid == busy) one = n->process[i].cpu;
		if (n->process[i].gpu > gpu) gpu = n->process[i].gpu, printf("  %s gpu %.1f%%\n", n->process[i].name, gpu * 100);
	}
	printf("one look costs %.1f ms\n", (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6);
	CHECK("a busy loop is one core", fabs(one - 1) < .15);
	CHECK("the total holds it", n->cpu.total * n->cpu.cores > .85);
	CHECK("memory adds up", n->memory.used + n->memory.cache + n->memory.free == n->memory.total);
	CHECK("this process is there", ss_started(getpid()) > 0);
	for (int i = 0; i < n->cpu.cores; i++) CHECK("a core's share", n->cpu.core[i] >= 0 && n->cpu.core[i] <= 1);
	ss_snapshot_free(n); ss_free(s);
	if (!failed) puts("PASS sysstat");
	return failed;
}
C
gcc -Wall -Wextra -fsanitize=address,undefined -g -D_GNU_SOURCE -I"$top/build/src/linux/monitor" "$t/m.c" "$top/build/src/linux/monitor/sysstat.c" -o "$t/m" -lm -ldl && ASAN_OPTIONS=detect_leaks=1 "$t/m"
