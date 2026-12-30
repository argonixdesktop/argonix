// argon_gpu.c - which GPU a program runs on when the computer has two
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The desktop and most programs stay on the main GPU, so the second one sleeps. Games and programs whose desktop entry
// asks for the faster GPU get it while the computer is plugged in. What the person chose for a program goes first.
#include "argon_gpu.h"
#include <dirent.h>
#include <errno.h>
#include <glob.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool read_line(const char *path, char *out, int size)
{
	FILE *f = fopen(path, "re");
	bool ok = f && fgets(out, size, f);

	if (f)
		fclose(f);
	if (ok)
		out[strcspn(out, "\n")] = '\0';
	else
		out[0] = '\0';
	return ok;
}

// the last part of what a link points to
static bool link_name(const char *path, char *out, int size)
{
	char target[PATH_MAX];
	ssize_t n = readlink(path, target, sizeof(target) - 1);

	if (n <= 0)
		return false;
	target[n] = '\0';
	const char *slash = strrchr(target, '/');
	return snprintf(out, size, "%s", slash ? slash + 1 : target) < size;
}

static int by_node(const struct dirent **a, const struct dirent **b)
{
	return strcmp((*a)->d_name, (*b)->d_name);
}

static int is_render(const struct dirent *e)
{
	return strncmp(e->d_name, "renderD", 7) == 0;
}

// whether a display hangs on the card of this render node: 2 the built-in one of a laptop, 1 another, 0 none
static int displays_on(const char *node)
{
	char path[PATH_MAX], status[32];
	int best = 0;
	struct dirent *e;

	snprintf(path, sizeof(path), "/sys/class/drm/%s/device/drm", node);
	DIR *cards = opendir(path);
	while (cards && (e = readdir(cards))) {
		glob_t found;

		if (strncmp(e->d_name, "card", 4) != 0)
			continue;
		snprintf(path, sizeof(path), "/sys/class/drm/%s-*/status", e->d_name);
		if (glob(path, 0, NULL, &found) != 0)
			continue;
		for (size_t i = 0; i < found.gl_pathc; i++) {
			const char *name = found.gl_pathv[i] + strlen("/sys/class/drm/") + strlen(e->d_name) + 1;

			if (!read_line(found.gl_pathv[i], status, sizeof(status)) || strcmp(status, "connected") != 0)
				continue;
			bool inside = strncmp(name, "eDP", 3) == 0 || strncmp(name, "LVDS", 4) == 0 || strncmp(name, "DSI", 3) == 0;
			if (best < (inside ? 2 : 1))
				best = inside ? 2 : 1;
		}
		globfree(&found);
	}
	if (cards)
		closedir(cards);
	return best;
}

int argon_gpus(argon_gpu *list, int max)
{
	struct dirent **names;
	int count = scandir("/sys/class/drm", &names, is_render, by_node), n = 0, main = -1, best = 0;

	for (int i = 0; i < count; i++) {
		char path[PATH_MAX], bus[32], value[8];
		argon_gpu g = { 0 };

		snprintf(path, sizeof(path), "/sys/class/drm/%s/device/subsystem", names[i]->d_name);
		// a virtual or a platform device is no second GPU to choose
		if (n < max && link_name(path, bus, sizeof(bus)) && strcmp(bus, "pci") == 0) {
			snprintf(g.node, sizeof(g.node), "/dev/dri/%.20s", names[i]->d_name);
			snprintf(path, sizeof(path), "/sys/class/drm/%s/device", names[i]->d_name);
			link_name(path, g.pci, sizeof(g.pci));
			snprintf(path, sizeof(path), "/sys/class/drm/%s/device/driver", names[i]->d_name);
			link_name(path, g.driver, sizeof(g.driver));
			snprintf(path, sizeof(path), "/sys/class/drm/%s/device/boot_vga", names[i]->d_name);
			// the one with the display, as the compositor's drm.c has it. What the firmware says decides between equals
			int score = displays_on(names[i]->d_name) * 2 + (read_line(path, value, sizeof(value)) && value[0] == '1');
			if (score > best) {
				best = score;
				main = n;
			}
			list[n++] = g;
		}
		free(names[i]);
	}
	if (count >= 0)
		free(names);
	if (main > 0) {
		argon_gpu g = list[main];

		memmove(list + 1, list, (size_t)main * sizeof(*list));
		list[0] = g;
	}
	if (n > 0)
		list[0].main = true;
	return n;
}

// 3 for NVIDIA's, 2 for a card with its own memory, 0 for one that is part of the processor
static int speed(const argon_gpu *gpu)
{
	char path[PATH_MAX], memory[32];

	if (strcmp(gpu->driver, "nvidia") == 0 || strcmp(gpu->driver, "nouveau") == 0)
		return 3;
	// Intel's graphics in the processor are always on the first bus
	if (strcmp(gpu->driver, "i915") == 0 || strcmp(gpu->driver, "xe") == 0)
		return strncmp(gpu->pci, "0000:00:", 8) == 0 ? 0 : 2;
	snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/mem_info_vram_total", gpu->pci);
	return read_line(path, memory, sizeof(memory)) && strtoull(memory, NULL, 10) < 2ull << 30 ? 0 : 2;
}

bool argon_gpu_second(argon_gpu *gpu)
{
	argon_gpu list[8];

	// a laptop whose display hangs on the fast one already has nothing faster to offer
	if (argon_gpus(list, 8) < 2 || speed(&list[1]) < speed(&list[0]))
		return false;
	*gpu = list[1];
	return true;
}

void argon_gpu_power(const argon_gpu *gpu, char *state, int size)
{
	char path[PATH_MAX];

	snprintf(path, sizeof(path), "/sys/bus/pci/devices/%s/power/runtime_status", gpu->pci);
	read_line(path, state, size);
}

bool argon_on_mains(void)
{
	DIR *d = opendir("/sys/class/power_supply");
	bool battery = false, plugged = false;
	struct dirent *e;

	while (d && (e = readdir(d))) {
		char path[PATH_MAX], kind[32], scope[32], online[8];

		if (e->d_name[0] == '.')
			continue;
		// the battery of a mouse or a pen says Device
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/scope", e->d_name);
		if (read_line(path, scope, sizeof(scope)) && strcmp(scope, "Device") == 0)
			continue;
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/type", e->d_name);
		read_line(path, kind, sizeof(kind));
		if (strcmp(kind, "Battery") == 0) {
			battery = true;
			continue;
		}
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/online", e->d_name);
		if (read_line(path, online, sizeof(online)) && online[0] != '0')
			plugged = true;
	}
	if (d)
		closedir(d);
	return plugged || !battery;
}

int argon_gpu_environment(const argon_gpu *gpu, char out[ARGON_GPU_VARIABLES][64])
{
	if (strcmp(gpu->driver, "nvidia") == 0) {
		snprintf(out[0], 64, "__NV_PRIME_RENDER_OFFLOAD=1");
		snprintf(out[1], 64, "__GLX_VENDOR_LIBRARY_NAME=nvidia");
		snprintf(out[2], 64, "__VK_LAYER_NV_optimus=NVIDIA_only");
		return 3;
	}
	// pci-0000_01_00_0, for Mesa's GL and Vulkan drivers
	snprintf(out[0], 64, "DRI_PRIME=pci-%s", gpu->pci);
	for (char *c = out[0] + 14; *c; c++)
		if (*c == ':' || *c == '.')
			*c = '_';
	return 1;
}

static bool choices_file(char *path, int size, bool make)
{
	const char *config = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	char dir[PATH_MAX];

	if (config && config[0] == '/')
		snprintf(dir, sizeof(dir), "%s/argon", config);
	else if (home)
		snprintf(dir, sizeof(dir), "%s/.config/argon", home);
	else
		return false;
	for (char *c = dir + 1; make && *c; c++)
		if (*c == '/') {
			*c = '\0';
			mkdir(dir, 0755);
			*c = '/';
		}
	if (make && mkdir(dir, 0755) != 0 && errno != EEXIST)
		return false;
	return snprintf(path, size, "%s/gpu", dir) < size;
}

static const char *const names[] = { "automatic", "save-power", "fast" };

argon_gpu_choice argon_gpu_chosen(const char *app)
{
	char path[PATH_MAX], line[512];
	argon_gpu_choice choice = ArgonGPUAutomatic;
	size_t n = strlen(app);
	FILE *f = choices_file(path, sizeof(path), false) ? fopen(path, "re") : NULL;

	while (f && fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\n")] = '\0';
		if (strncmp(line, app, n) == 0 && line[n] == '=')
			choice = strcmp(line + n + 1, names[2]) == 0 ? ArgonGPUFast : strcmp(line + n + 1, names[1]) == 0 ? ArgonGPUSavePower : ArgonGPUAutomatic;
	}
	if (f)
		fclose(f);
	return choice;
}

bool argon_gpu_choose(const char *app, argon_gpu_choice choice)
{
	char path[PATH_MAX], part[PATH_MAX + 8], line[512];
	size_t n = strlen(app);
	FILE *in, *out;

	if (n == 0 || n > 400 || strpbrk(app, "=\n") || !choices_file(path, sizeof(path), true))
		return false;
	snprintf(part, sizeof(part), "%s.new", path);
	if (!(out = fopen(part, "we")))
		return false;
	if ((in = fopen(path, "re"))) {
		while (fgets(line, sizeof(line), in))
			if (strncmp(line, app, n) != 0 || line[n] != '=')
				fputs(line, out);
		fclose(in);
	}
	if (choice != ArgonGPUAutomatic)
		fprintf(out, "%s=%s\n", app, names[choice]);
	bool ok = !ferror(out);
	if (fclose(out) != 0 || !ok || rename(part, path) != 0) {
		unlink(part);
		return false;
	}
	return true;
}

int argon_gpu_switch(bool *restart)
{
	static const char *const places[] = { "/sys/class/firmware-attributes/asus-armoury/attributes/gpu_mux_mode/current_value",
	                                      "/sys/devices/platform/asus-nb-wmi/gpu_mux_mode" };
	char now[8], start[8];

	*restart = false;
	// argonix-graphics does nothing on the live system
	if (access("/run/archiso", F_OK) == 0)
		return -1;
	for (int i = 0; i < 2; i++) {
		if (!read_line(places[i], now, sizeof(now)) || (now[0] != '0' && now[0] != '1'))
			continue;
		// what the computer started with and what was chosen since
		if (!read_line("/run/argonix-graphics", start, sizeof(start)) || strlen(start) != 3)
			return now[0] - '0';
		*restart = start[0] != start[2];
		return start[2] == '1';
	}
	return -1;
}

bool argon_gpu_for_games(argon_gpu *gpu)
{
	const char *desktop = getenv("ARGON_GPU");
	argon_gpu list[8];

	if (argon_gpu_second(gpu))
		return true;
	// programs draw where the desktop does. When that is the CPU after a crash, games still get a GPU
	if (!desktop || strcmp(desktop, "cpu") != 0 || argon_gpus(list, 8) < 1)
		return false;
	*gpu = list[0];
	return true;
}

bool argon_gpu_wants_second(const char *app, bool demanding)
{
	switch (argon_gpu_chosen(app)) {
	case ArgonGPUFast: return true;
	case ArgonGPUSavePower: return false;
	default: return demanding && argon_on_mains();
	}
}
