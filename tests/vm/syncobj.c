// linux-drm-syncobj-v1 and wp-tearing-control-v1 against the compositor, with buffers this program says are not drawn yet.
// tests/vm/games.sh builds and runs it. Prints PASS or FAIL
#include <drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <gbm.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xf86drm.h>
#include "linux-dmabuf-v1-client-protocol.h"
#include "linux-drm-syncobj-v1-client-protocol.h"
#include "tearing-control-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct xdg_wm_base *shell;
static struct zwp_linux_dmabuf_v1 *dmabuf;
static struct wp_linux_drm_syncobj_manager_v1 *manager;
static struct wp_tearing_control_manager_v1 *tearing;
static struct wl_surface *surface;
static struct wp_linux_drm_syncobj_surface_v1 *sync_surface;
static struct wp_linux_drm_syncobj_timeline_v1 *timeline;
static struct wl_buffer *buffers[4];
static uint32_t handle;
static int fd, width, height, frames, failed;
static bool configured;

static void say(bool ok, const char *what) { printf("%s: %s\n", ok ? "PASS" : "FAIL", what); fflush(stdout); failed |= !ok; }

static void global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v)
{
	if (!strcmp(i, "wl_compositor")) compositor = wl_registry_bind(r, name, &wl_compositor_interface, 4);
	if (!strcmp(i, "xdg_wm_base")) shell = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
	if (!strcmp(i, "zwp_linux_dmabuf_v1")) dmabuf = wl_registry_bind(r, name, &zwp_linux_dmabuf_v1_interface, 3);
	if (!strcmp(i, "wp_linux_drm_syncobj_manager_v1")) manager = wl_registry_bind(r, name, &wp_linux_drm_syncobj_manager_v1_interface, 1);
	if (!strcmp(i, "wp_tearing_control_manager_v1")) tearing = wl_registry_bind(r, name, &wp_tearing_control_manager_v1_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t name) {}
static const struct wl_registry_listener registry_listener = { global, gone };
static void ping(void *d, struct xdg_wm_base *s, uint32_t serial) { xdg_wm_base_pong(s, serial); }
static const struct xdg_wm_base_listener shell_listener = { ping };
static void surface_configure(void *d, struct xdg_surface *s, uint32_t serial) { xdg_surface_ack_configure(s, serial); configured = width > 0; }
static const struct xdg_surface_listener xdg_surface_listener = { surface_configure };
static void top_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *s) { if (w) width = w, height = h; }
static void top_close(void *d, struct xdg_toplevel *t) {}
static const struct xdg_toplevel_listener top_listener = { .configure = top_configure, .close = top_close };
static void frame_done(void *d, struct wl_callback *c, uint32_t t) { frames++; wl_callback_destroy(c); }
static const struct wl_callback_listener frame_listener = { frame_done };

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

// takes events for that long, or until there were as many frames
static bool events(double seconds, int until)
{
	for (double end = now() + seconds; now() < end && (!until || frames < until);) {
		struct pollfd p = { wl_display_get_fd(display), POLLIN, 0 };
		while (wl_display_prepare_read(display)) wl_display_dispatch_pending(display);
		wl_display_flush(display);
		if (poll(&p, 1, 10) > 0) wl_display_read_events(display); else wl_display_cancel_read(display);
		if (wl_display_dispatch_pending(display) < 0) return false;
	}
	return true;
}
static void reach(uint64_t point) { drmSyncobjTimelineSignal(fd, &handle, &point, 1); }
static bool reached(uint64_t point, double seconds)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return drmSyncobjTimelineWait(fd, &handle, &point, 1, t.tv_sec * 1000000000ll + t.tv_nsec + (int64_t)(seconds * 1e9), DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, NULL) == 0;
}
static uint32_t release_handle;
static struct wp_linux_drm_syncobj_timeline_v1 *release_timeline;
static bool released(uint64_t point, double seconds) { uint32_t h = handle; handle = release_handle; bool r = reached(point, seconds); handle = h; return r; }

static struct wp_linux_drm_syncobj_timeline_v1 *make_timeline(uint32_t *h)
{
	int out;
	drmSyncobjCreate(fd, 0, h); drmSyncobjHandleToFD(fd, *h, &out);
	struct wp_linux_drm_syncobj_timeline_v1 *t = wp_linux_drm_syncobj_manager_v1_import_timeline(manager, out);
	close(out);
	return t;
}

static void commit(struct wl_buffer *b, uint64_t point)
{
	wl_surface_attach(surface, b, 0, 0);
	wl_surface_damage(surface, 0, 0, width, height);
	if (point) {
		wp_linux_drm_syncobj_surface_v1_set_acquire_point(sync_surface, timeline, 0, point);
		wp_linux_drm_syncobj_surface_v1_set_release_point(sync_surface, release_timeline, 0, point);
	}
	wl_callback_add_listener(wl_surface_frame(surface), &frame_listener, NULL);
	wl_surface_commit(surface);
	wl_display_flush(display);
}

static void start(void)
{
	display = wl_display_connect(NULL);
	if (!display) { say(false, "no display"); exit(1); }
	wl_registry_add_listener(wl_display_get_registry(display), &registry_listener, NULL);
	wl_display_roundtrip(display);
	if (!manager || !tearing || !dmabuf) { say(false, "the compositor offers explicit sync and tearing control"); exit(1); }
	fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
	xdg_wm_base_add_listener(shell, &shell_listener, NULL);
	surface = wl_compositor_create_surface(compositor);
	struct xdg_surface *x = xdg_wm_base_get_xdg_surface(shell, surface);
	struct xdg_toplevel *t = xdg_surface_get_toplevel(x);
	xdg_surface_add_listener(x, &xdg_surface_listener, NULL); xdg_toplevel_add_listener(t, &top_listener, NULL);
	xdg_toplevel_set_title(t, "syncobj"); xdg_toplevel_set_fullscreen(t, NULL);
	wl_surface_commit(surface);
	while (!configured && wl_display_dispatch(display) >= 0);
	struct gbm_device *g = gbm_create_device(fd);
	for (int i = 0; i < 4; i++) {
		struct gbm_bo *bo = gbm_bo_create(g, width, height, GBM_FORMAT_XRGB8888, GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING);
		if (!bo) { say(false, "no buffer"); exit(1); }
		uint32_t stride; void *data = NULL, *p = gbm_bo_map(bo, 0, 0, width, height, GBM_BO_TRANSFER_WRITE, &stride, &data);
		static const uint32_t colours[] = { 0xffcc3333, 0xff33cc33, 0xff3333cc, 0xffcccc33 };
		for (int y = 0; p && y < height; y++) for (int c = 0; c < width; c++) ((uint32_t *)((char *)p + y * stride))[c] = colours[i];
		if (p) gbm_bo_unmap(bo, data);
		struct zwp_linux_buffer_params_v1 *b = zwp_linux_dmabuf_v1_create_params(dmabuf);
		int out = gbm_bo_get_fd(bo);
		zwp_linux_buffer_params_v1_add(b, out, 0, gbm_bo_get_offset(bo, 0), gbm_bo_get_stride(bo), 0, 0);
		buffers[i] = zwp_linux_buffer_params_v1_create_immed(b, width, height, DRM_FORMAT_XRGB8888, 0);
		wl_display_flush(display); close(out);
	}
	sync_surface = wp_linux_drm_syncobj_manager_v1_get_surface(manager, surface);
	timeline = make_timeline(&handle); release_timeline = make_timeline(&release_handle);
	events(.2, 0);
}

// a mistake on purpose, in a program of its own as it ends the connection
static uint32_t mistake(int kind)
{
	int p[2]; uint32_t code = 0;
	if (pipe(p)) return 0;
	if (fork() == 0) {
		start();
		if (kind == 0) commit(buffers[0], 0);
		else if (kind == 1) { wp_linux_drm_syncobj_surface_v1_set_acquire_point(sync_surface, timeline, 0, 1); wl_surface_commit(surface); }
		else {
			wl_surface_attach(surface, buffers[0], 0, 0);
			wp_linux_drm_syncobj_surface_v1_set_acquire_point(sync_surface, timeline, 0, 5);
			wp_linux_drm_syncobj_surface_v1_set_release_point(sync_surface, timeline, 0, 5);
			wl_surface_commit(surface);
		}
		wl_display_roundtrip(display);
		code = wl_display_get_error(display) == EPROTO ? wl_display_get_protocol_error(display, NULL, NULL) : 0;
		(void)!write(p[1], &code, sizeof(code)); _exit(0);
	}
	close(p[1]); (void)!read(p[0], &code, sizeof(code)); close(p[0]); wait(NULL);
	return code;
}

int main(void)
{
	say(mistake(0) == WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_NO_ACQUIRE_POINT, "a buffer without points is refused");
	say(mistake(1) == WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_NO_BUFFER, "points without a buffer are refused");
	say(mistake(2) == WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_CONFLICTING_POINTS, "a release before the acquire is refused");
	start();
	reach(1); commit(buffers[0], 1);
	say(events(2, 1) && frames == 1, "a drawn buffer is shown");
	commit(buffers[1], 2);
	events(.5, 0);
	say(frames == 1, "one that is not drawn waits");
	say(!released(1, 0), "the buffer on the screen is not released meanwhile");
	reach(2);
	say(events(2, 2) && frames == 2, "it is shown once it is drawn");
	say(released(1, 1), "the one before it is released then");
	// three in a row, the last drawn first
	commit(buffers[2], 3); commit(buffers[3], 4); commit(buffers[0], 5);
	events(.3, 0);
	say(frames == 2 && !released(2, 0), "a row of undrawn buffers waits");
	reach(3);
	events(.3, 0);
	say(frames == 3 && released(2, 0) && !released(3, 0), "the first of them comes alone");
	reach(5);
	events(1, 5);
	say(frames == 5 && released(4, 1) && !released(5, 0), "the others follow in their order");
	// tearing: compositor's log tells how these went out
	struct wp_tearing_control_v1 *t = wp_tearing_control_manager_v1_get_tearing_control(tearing, surface);
	fprintf(stderr, "vsync\n");
	for (int i = 0; i < 20; i++) { reach(6 + i); commit(buffers[i % 4], 6 + i); events(1, 6 + i); }
	printf("tearing asked for\n"); fflush(stdout);
	wp_tearing_control_v1_set_presentation_hint(t, WP_TEARING_CONTROL_V1_PRESENTATION_HINT_ASYNC);
	for (int i = 20; i < 40; i++) { reach(6 + i); commit(buffers[i % 4], 6 + i); events(1, 6 + i); }
	say(frames == 45, "frames go on with tearing asked for");
	// the picture shows whether the bars are covered
	if (getenv("HOLD")) events(atof(getenv("HOLD")), 0);
	// gone with commits still waiting
	commit(buffers[0], 60); commit(buffers[1], 61);
	wl_display_roundtrip(display);
	wl_display_disconnect(display);
	say(released(45, 1) && released(60, 1) && released(61, 1), "a program that ends gets its waiting buffers back");
	return failed;
}
