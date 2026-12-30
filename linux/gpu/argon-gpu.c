// argon-gpu - what the GPUs are doing, and changing it by hand
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "argon_gpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

// the compositor's answer, false when it does not run or says error
static bool ask(const char *request)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	char line[256];
	bool ok = true;

	if (!runtime || snprintf(a.sun_path, sizeof(a.sun_path), "%s/argon/gpu", runtime) >= (int)sizeof(a.sun_path) ||
	    connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || write(fd, request, strlen(request)) < 0) {
		fprintf(stderr, "argon-gpu: Argon's compositor is not running with a GPU here\n");
		close(fd);
		return false;
	}
	FILE *f = fdopen(fd, "r");
	while (fgets(line, sizeof(line), f)) {
		if (strncmp(line, "error", 5) == 0)
			ok = false;
		fputs(line, ok ? stdout : stderr);
	}
	fclose(f);
	return ok;
}

static int usage(void)
{
	fputs("argon-gpu                      what draws the desktop, and the GPUs\n"
	      "argon-gpu use auto|cpu|NODE    draw the desktop on another GPU, now\n"
	      "argon-gpu run COMMAND...       run a program on the second GPU\n"
	      "argon-gpu app NAME [automatic|save-power|fast]\n"
	      "                               the GPU for a program from now on, by its desktop entry's name\n", stderr);
	return 2;
}

int main(int argc, char **argv)
{
	argon_gpu list[8], second;

	if (argc == 1 || strcmp(argv[1], "status") == 0) {
		int n = argon_gpus(list, 8);

		for (int i = 0; i < n; i++) {
			char power[32];

			argon_gpu_power(&list[i], power, sizeof(power));
			printf("%s %s %s%s%s\n", list[i].node, list[i].pci, list[i].driver, list[i].main ? ", main" : ", second",
			       strcmp(power, "suspended") == 0 ? ", asleep" : "");
		}
		printf("power %s\n", argon_on_mains() ? "mains" : "battery");
		return ask("status") ? 0 : 1;
	}
	if (strcmp(argv[1], "use") == 0 && argc == 3) {
		char request[96];

		snprintf(request, sizeof(request), "use %s", argv[2]);
		return ask(request) ? 0 : 1;
	}
	if (strcmp(argv[1], "run") == 0 && argc > 2) {
		if (argon_gpu_second(&second)) {
			char set[ARGON_GPU_VARIABLES][64];
			int n = argon_gpu_environment(&second, set);

			for (int i = 0; i < n; i++)
				putenv(set[i]);
			execvp(argv[2], argv + 2);
		} else {
			fprintf(stderr, "argon-gpu: there is one GPU, it runs there\n");
			execvp(argv[2], argv + 2);
		}
		perror(argv[2]);
		return 127;
	}
	if (strcmp(argv[1], "app") == 0 && (argc == 3 || argc == 4)) {
		static const char *const names[] = { "automatic", "save-power", "fast" };

		if (argc == 3) {
			puts(names[argon_gpu_chosen(argv[2])]);
			return 0;
		}
		for (int i = 0; i < 3; i++)
			if (strcmp(argv[3], names[i]) == 0)
				return argon_gpu_choose(argv[2], (argon_gpu_choice)i) ? 0 : 1;
	}
	return usage();
}
