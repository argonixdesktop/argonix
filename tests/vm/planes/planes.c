// linux-dmabuf-v1 with pictures of more than one plane, as Intel's and AMD's drivers make them when they compress. A program that
// brings one must not be thrown out for it: it is taken, or refused with an event. Prints PASS or FAIL
#include <drm_fourcc.h>
#include <fcntl.h>
#include <gbm.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>
#include "linux-dmabuf-v1-client-protocol.h"

static struct zwp_linux_dmabuf_v1 *dmabuf;
static int answer, bad;

static void global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v)
{
	if (!strcmp(i, "zwp_linux_dmabuf_v1")) dmabuf = wl_registry_bind(r, name, &zwp_linux_dmabuf_v1_interface, 3);
}
static void gone(void *d, struct wl_registry *r, uint32_t name) {}
static const struct wl_registry_listener registry = { global, gone };
static void created(void *d, struct zwp_linux_buffer_params_v1 *p, struct wl_buffer *b) { answer = 1; wl_buffer_destroy(b); }
static void refused(void *d, struct zwp_linux_buffer_params_v1 *p) { answer = 2; }
static const struct zwp_linux_buffer_params_v1_listener params = { created, refused };

// PLANES says which are sent, in that order. What came: 1 a buffer, 2 a refusal, 0 nothing, -1 thrown out
static int offer(const char *planes, uint64_t modifier, bool immediately)
{
	struct wl_display *display = wl_display_connect(NULL);
	struct wl_registry *r = wl_display_get_registry(display);
	int card = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
	struct gbm_device *gbm = gbm_create_device(card);
	struct gbm_bo *bo = gbm_bo_create(gbm, 256, 256, GBM_FORMAT_XRGB8888, GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR);

	dmabuf = NULL; answer = 0;
	wl_registry_add_listener(r, &registry, NULL);
	wl_display_roundtrip(display);
	if (!bo || !dmabuf) { printf("FAIL: no buffer or no linux-dmabuf\n"); bad = 1; return 0; }
	struct zwp_linux_buffer_params_v1 *p = zwp_linux_dmabuf_v1_create_params(dmabuf);
	zwp_linux_buffer_params_v1_add_listener(p, &params, NULL);
	for (const char *c = planes; *c; c++) {
		int fd = gbm_bo_get_fd(bo);
		zwp_linux_buffer_params_v1_add(p, fd, *c - '0', 0, gbm_bo_get_stride(bo), modifier >> 32, modifier & 0xffffffff);
		close(fd);
	}
	if (immediately) zwp_linux_buffer_params_v1_create_immed(p, 256, 256, DRM_FORMAT_XRGB8888, 0);
	else zwp_linux_buffer_params_v1_create(p, 256, 256, DRM_FORMAT_XRGB8888, 0);
	int alive = wl_display_roundtrip(display) >= 0 && wl_display_roundtrip(display) >= 0;
	gbm_bo_destroy(bo); gbm_device_destroy(gbm); close(card); wl_display_disconnect(display);
	return alive ? answer : -1;
}
static void say(bool ok, const char *what, int got) { printf("%s: %s (%d)\n", ok ? "PASS" : "FAIL", what, got); bad |= !ok; }

int main(void)
{
	int a;
	a = offer("0", DRM_FORMAT_MOD_LINEAR, false); say(a == 1, "one plane is taken", a);
	a = offer("01", I915_FORMAT_MOD_Y_TILED_CCS, false); say(a == 1 || a == 2, "two planes, compressed: an answer, the program goes on", a);
	a = offer("10", I915_FORMAT_MOD_Y_TILED_CCS, false); say(a == 1 || a == 2, "in another order", a);
	a = offer("012", DRM_FORMAT_MOD_LINEAR, false); say(a == 1 || a == 2, "three planes", a);
	a = offer("01", DRM_FORMAT_MOD_INVALID, false); say(a == 1, "two planes of a layout without a name", a);
	a = offer("01", I915_FORMAT_MOD_Y_TILED_CCS, true); say(a >= 0, "two planes at once, as Chromium does it", a);
	a = offer("00", DRM_FORMAT_MOD_LINEAR, false); say(a == -1, "the same plane twice is still a mistake", a);
	a = offer("02", DRM_FORMAT_MOD_LINEAR, false); say(a == -1, "and so is one left out", a);
	a = offer("1", DRM_FORMAT_MOD_LINEAR, false); say(a == -1, "and no first one", a);
	return bad;
}
