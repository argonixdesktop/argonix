// gpu.c - which GPU draws the desktop, and what happens when it fails
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// The GPU the display hangs on draws it, so a second, faster one can sleep. When a GPU is reset or refuses to draw, the
// same one is tried again with a fresh context, then the other GPUs, and then the CPU. Windows, programs and the display
// mode stay as they are. While something else stands in, the first choice is tried again after a while, less and less
// often if it keeps failing.
//
// $XDG_RUNTIME_DIR/argon/gpu is a socket that takes one line: "status", "use auto", "use cpu" or "use /dev/dri/renderDN",
// and with ARGON_GPU_TEST set "fail", which has the renderer in use report a reset.

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server.h>
#include <wld/drm.h>
#include <wld/wld.h>

#include "gpu.h"
#include "backend.h"
#include "compositor.h"
#include "dmabuf.h"
#include "drm.h"
#include "internal.h"
#include "util.h"

#define MAX_GPUS 8
// failures this close together are one fault
#define FAULT_MS 60000
#define TRIES 3
#define FIRST_REST_MS 15000
#define LONGEST_REST_MS 600000

struct gpu {
	char node[64];
	// in the current fault
	unsigned failures;
	uint64_t failed_at;
	// not before this
	uint64_t rested_at;
	uint32_t rest;
};

static struct {
	struct wld_context *context;
	struct gpu gpus[MAX_GPUS];
	unsigned count;
	// what should draw, and what does. NULL is the CPU
	struct gpu *wanted, *current;
	// ARGON_GPU=soft
	bool software;
	unsigned switches;
	struct wl_event_source *timer, *listener;
	char socket[108];
} gpu;

static uint64_t
now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static bool
is_software(const char *name)
{
	return strstr(name, "llvmpipe") || strstr(name, "softpipe") || strstr(name, "swrast");
}

// a renderer on that GPU which has shown it can draw into a buffer the display takes
static bool
draws(struct wld_renderer *renderer, enum wld_drm_scanout kind)
{
	struct wld_buffer *probe;
	bool works = false;

	if (!wld_drm_set_scanout(gpu.context, kind))
		return false;
	probe = wld_create_buffer(gpu.context, 256, 64, WLD_FORMAT_XRGB8888, WLD_DRM_FLAG_SCANOUT);
	if (probe) {
		pixman_region32_t all;

		pixman_region32_init_rect(&all, 0, 0, 256, 64);
		pixman_region32_union(&probe->damage, &probe->damage, &all);
		pixman_region32_fini(&all);
		if (wld_set_target_buffer(renderer, probe)) {
			wld_fill_rectangle(renderer, 0xff336699, 0, 0, 256, 64);
			wld_flush(renderer);
			works = !wld_gl_failed(renderer) && drm_get_framebuffer(swc.drm->main, probe) != 0;
		}
		wld_buffer_unreference(probe);
	}
	return works;
}

static struct wld_renderer *
open_gpu(const char *node, bool software_too, bool *hopeless)
{
	struct wld_renderer *renderer = wld_gl_create_renderer_on(node);
	bool software, works = false;

	if (!renderer)
		return NULL;
	software = is_software(wld_gl_renderer_name(renderer));
	if (!software_too && software) {
		fprintf(stderr, "neuswc: %s has no GPU\n", node);
		*hopeless = true;
		wld_destroy_renderer(renderer);
		return NULL;
	}
	// buffers of the GPU the display hangs on in its own layout, plain ones for another
	if (!software) {
		works = strcmp(node, gpu.gpus[0].node) == 0 && draws(renderer, WLD_DRM_SCANOUT_GPU);
		if (!works && !wld_gl_failed(renderer))
			works = draws(renderer, WLD_DRM_SCANOUT_LINEAR);
	}
	if (!works && !wld_gl_failed(renderer))
		works = draws(renderer, WLD_DRM_SCANOUT_CPU);
	if (!works) {
		fprintf(stderr, "neuswc: %s cannot draw into the display's buffers\n", wld_gl_renderer_name(renderer));
		wld_destroy_renderer(renderer);
		return NULL;
	}
	return renderer;
}

static void
add_gpu(const char *node)
{
	for (unsigned i = 0; i < gpu.count; i++)
		if (strcmp(gpu.gpus[i].node, node) == 0)
			return;
	if (gpu.count < MAX_GPUS)
		snprintf(gpu.gpus[gpu.count++].node, sizeof(gpu.gpus[0].node), "%s", node);
}

static void
find_gpus(void)
{
	glob_t nodes;

	if (glob("/dev/dri/renderD*", 0, NULL, &nodes) != 0)
		return;
	for (size_t i = 0; i < nodes.gl_pathc; i++)
		add_gpu(nodes.gl_pathv[i]);
	globfree(&nodes);
}

static struct gpu *
gpu_named(const char *node)
{
	char real[64];

	for (unsigned i = 0; i < gpu.count; i++)
		if (strcmp(gpu.gpus[i].node, node) == 0 ||
		    (wld_gl_pci_render_node(node, real, sizeof(real)) && strcmp(gpu.gpus[i].node, real) == 0))
			return &gpu.gpus[i];
	return NULL;
}

static void
rest(struct gpu *g)
{
	g->rest = g->rest ? MIN(g->rest * 2, LONGEST_REST_MS) : FIRST_REST_MS;
	g->rested_at = now_ms() + g->rest;
	g->failures = 0;
}

static struct wld_renderer *
try_gpu(struct gpu *g)
{
	bool hopeless = false;
	// the second GPU of a virtual machine has only llvmpipe
	struct wld_renderer *renderer = open_gpu(g->node, getenv("ARGON_GPU_TEST") != NULL, &hopeless);

	if (hopeless)
		g->rested_at = UINT64_MAX;
	else if (!renderer)
		rest(g);
	return renderer;
}

static struct wld_renderer *
cpu_renderer(void)
{
	wld_drm_set_scanout(gpu.context, WLD_DRM_SCANOUT_CPU);
	return wld_create_renderer(gpu.context);
}

// the first of these that draws: the one wanted, any other, the CPU
static struct wld_renderer *
choose(struct gpu **chosen)
{
	struct wld_renderer *renderer;
	uint64_t now = now_ms();

	*chosen = NULL;
	if (!gpu.wanted)
		return cpu_renderer();
	if (now >= gpu.wanted->rested_at && (renderer = try_gpu(gpu.wanted))) {
		*chosen = gpu.wanted;
		return renderer;
	}
	for (unsigned i = 0; i < gpu.count; i++) {
		struct gpu *g = &gpu.gpus[i];

		if (g != gpu.wanted && now >= g->rested_at && (renderer = try_gpu(g))) {
			*chosen = g;
			return renderer;
		}
	}
	return cpu_renderer();
}

static void
announce(struct wld_renderer *renderer)
{
	fprintf(stderr, "neuswc: compositing on %s\n", wld_is_gl(renderer) ? wld_gl_renderer_name(renderer) : "the CPU");
}

bool
gpu_may_draw(void)
{
	return gpu.current || (gpu.wanted && gpu.wanted->rested_at != UINT64_MAX);
}

static void
plan_return(void)
{
	uint64_t now = now_ms();

	if (!gpu.timer)
		return;
	if (gpu.software || !gpu.wanted || gpu.current == gpu.wanted || gpu.wanted->rested_at == UINT64_MAX)
		wl_event_source_timer_update(gpu.timer, 0);
	else
		wl_event_source_timer_update(gpu.timer, gpu.wanted->rested_at > now ? (int)(gpu.wanted->rested_at - now) : 1);
}

// programs hear where buffers should come from now. Only the GPU the display hangs on takes the layouts of its own
// programs, another one and the CPU read linear ones
static void
tell_programs(void)
{
	const char *node = gpu.current ? gpu.current->node : gpu.gpus[0].node;

	swc_dmabuf_use(swc.backend->renderer, node, gpu.current == &gpu.gpus[0]);
}

static void
use(struct wld_renderer *renderer, struct gpu *chosen)
{
	swc.backend->renderer = renderer;
	gpu.current = chosen;
	gpu.switches++;
	announce(renderer);
	tell_programs();
	plan_return();
	compositor_renew_buffers();
	compositor_damage_all();
}

bool
gpu_check(void)
{
	struct wld_renderer *renderer = swc.backend->renderer;
	struct gpu *chosen = NULL, *failed = gpu.current;
	uint64_t now = now_ms();

	if (!wld_is_gl(renderer) || !wld_gl_failed(renderer))
		return false;
	fprintf(stderr, "neuswc: %s failed\n", wld_gl_renderer_name(renderer));
	if (failed) {
		if (now - failed->failed_at > FAULT_MS)
			failed->failures = 0;
		// it had recovered for good
		if (now - failed->failed_at > LONGEST_REST_MS)
			failed->rest = 0;
		failed->failed_at = now;
		if (++failed->failures >= TRIES)
			rest(failed);
	}
	// its context is worth nothing now, and a driver may give no second one beside it
	swc.backend->renderer = NULL;
	wld_destroy_renderer(renderer);
	gpu.software = false;
	renderer = choose(&chosen);
	if (!renderer) {
		ERROR("Nothing can draw the desktop any more\n");
		exit(1);
	}
	use(renderer, chosen);
	return true;
}

static bool
move_to(struct gpu *g)
{
	struct wld_renderer *old = swc.backend->renderer, *renderer = g ? try_gpu(g) : cpu_renderer();

	if (!renderer) {
		wld_drm_set_scanout(gpu.context, !gpu.current ? WLD_DRM_SCANOUT_CPU :
		                    gpu.current == &gpu.gpus[0] ? WLD_DRM_SCANOUT_GPU : WLD_DRM_SCANOUT_LINEAR);
		return false;
	}
	use(renderer, g);
	gpu.software = false;
	wld_destroy_renderer(old);
	return true;
}

static int
handle_timer(void *data)
{
	(void)data;
	if (gpu.wanted && gpu.current != gpu.wanted) {
		fprintf(stderr, "neuswc: trying %s again\n", gpu.wanted->node);
		if (!swc.active)
			gpu.wanted->rested_at = now_ms() + FIRST_REST_MS;
		else
			move_to(gpu.wanted);
	}
	plan_return();
	return 0;
}

static void
answer(FILE *out, char *line)
{
	line[strcspn(line, "\r\n")] = '\0';
	if (strcmp(line, "status") == 0) {
		struct wld_renderer *renderer = swc.backend->renderer;

		fprintf(out, "renderer %s\n", wld_is_gl(renderer) ? wld_gl_renderer_name(renderer) : "CPU");
		fprintf(out, "node %s\n", gpu.current ? gpu.current->node : "none");
		fprintf(out, "wanted %s\n", gpu.wanted ? gpu.wanted->node : gpu.software ? "software" : "cpu");
		fprintf(out, "display %s\n", gpu.gpus[0].node);
		for (unsigned i = 0; i < gpu.count; i++)
			fprintf(out, "gpu %s\n", gpu.gpus[i].node);
		fprintf(out, "switches %u\n", gpu.switches);
	} else if (strncmp(line, "use ", 4) == 0) {
		const char *name = line + 4;
		struct gpu *g = strcmp(name, "auto") == 0 ? &gpu.gpus[0] : gpu_named(name);

		if (!g && strcmp(name, "cpu") != 0) {
			fprintf(out, "error no such GPU\n");
			return;
		}
		// asked for by hand, so any rest it had to take is over
		if (g)
			g->rest = 0, g->rested_at = 0;
		if (g == gpu.current && !gpu.software) {
			gpu.wanted = g;
			fprintf(out, "ok\n");
		} else if (move_to(g)) {
			gpu.wanted = g;
			fprintf(out, "ok\n");
		} else {
			fprintf(out, "error it cannot draw the desktop\n");
		}
		plan_return();
	} else if (strcmp(line, "fail") == 0 && getenv("ARGON_GPU_TEST")) {
		wld_gl_lose(swc.backend->renderer);
		compositor_damage_all();
		fprintf(out, "ok\n");
	} else {
		fprintf(out, "error status, use auto, use cpu or use NODE\n");
	}
}

static int
handle_request(int fd, uint32_t mask, void *data)
{
	int client = accept4(fd, NULL, NULL, SOCK_CLOEXEC);
	// a client that sends nothing must not hold up the desktop
	struct timeval limit = { .tv_usec = 100000 };
	char line[128];
	ssize_t length;
	FILE *out;

	(void)mask;
	(void)data;
	if (client < 0)
		return 0;
	setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
	setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
	length = read(client, line, sizeof(line) - 1);
	if (length <= 0 || !(out = fdopen(client, "w"))) {
		close(client);
		return 0;
	}
	line[length] = '\0';
	answer(out, line);
	fclose(out);
	return 0;
}

static void
listen_for_requests(void)
{
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	struct sockaddr_un address = { .sun_family = AF_UNIX };
	char directory[100];
	int fd;

	if (!runtime || snprintf(directory, sizeof(directory), "%s/argon", runtime) >= (int)sizeof(directory) - 4)
		return;
	mkdir(directory, 0700);
	snprintf(gpu.socket, sizeof(gpu.socket), "%s/gpu", directory);
	memcpy(address.sun_path, gpu.socket, sizeof(address.sun_path));
	unlink(gpu.socket);
	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd >= 0 && bind(fd, (struct sockaddr *)&address, sizeof(address)) == 0 && chmod(gpu.socket, 0600) == 0 && listen(fd, 4) == 0)
		gpu.listener = wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE, handle_request, NULL);
	// the loop has a descriptor of its own
	if (!gpu.listener) {
		WARNING("No requests about the GPU: %s\n", strerror(errno));
		if (fd >= 0)
			close(fd);
	}
}

struct wld_renderer *
gpu_initialize(struct wld_context *context, const char *display_node)
{
	const char *asked = getenv("ARGON_GPU");
	struct wld_renderer *renderer;

	gpu.context = context;
	add_gpu(display_node);
	find_gpus();
	gpu.wanted = &gpu.gpus[0];
	if (asked && strcmp(asked, "cpu") == 0) {
		gpu.wanted = NULL;
	} else if (asked && (strcmp(asked, "soft") == 0 || strcmp(asked, "llvmpipe") == 0)) {
		gpu.wanted = NULL;
		if ((renderer = open_gpu("soft", true, NULL))) {
			gpu.software = true;
			announce(renderer);
			return renderer;
		}
	} else if (asked && *asked && strcmp(asked, "auto") != 0) {
		struct gpu *g = gpu_named(asked);

		if (g)
			gpu.wanted = g;
		else
			fprintf(stderr, "neuswc: no GPU %s\n", asked);
	}
	if ((renderer = choose(&gpu.current)))
		announce(renderer);
	return renderer;
}

void
gpu_start(void)
{
	gpu.timer = wl_event_loop_add_timer(swc.event_loop, handle_timer, NULL);
	tell_programs();
	plan_return();
	listen_for_requests();
}

void
gpu_finalize(void)
{
	if (gpu.timer)
		wl_event_source_remove(gpu.timer);
	if (gpu.listener)
		wl_event_source_remove(gpu.listener);
	if (gpu.socket[0])
		unlink(gpu.socket);
}
