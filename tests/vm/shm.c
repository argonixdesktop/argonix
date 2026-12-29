// what a program may do to the memory it shares with the compositor, and what a faulty one does. The desktop has to outlive it.
// tests/vm/shm.sh runs it. Prints PASS or FAIL
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct xdg_wm_base *shell;
static struct wl_surface *window;
static uint32_t entered;
static bool configured, inside;
static int failed;

static void say(bool ok, const char *what) { printf("%s: %s\n", ok ? "PASS" : "FAIL", what); fflush(stdout); failed |= !ok; }
static void global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v)
{
	if (!strcmp(i, "wl_compositor")) compositor = wl_registry_bind(r, name, &wl_compositor_interface, 4);
	if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	if (!strcmp(i, "wl_seat")) seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
	if (!strcmp(i, "xdg_wm_base")) shell = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t name) {}
static const struct wl_registry_listener registry_listener = { global, gone };
static void ping(void *d, struct xdg_wm_base *s, uint32_t serial) { xdg_wm_base_pong(s, serial); }
static const struct xdg_wm_base_listener shell_listener = { ping };
static void surface_configure(void *d, struct xdg_surface *s, uint32_t serial) { xdg_surface_ack_configure(s, serial); configured = true; }
static const struct xdg_surface_listener xdg_surface_listener = { surface_configure };
static void top_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *s) {}
static void top_close(void *d, struct xdg_toplevel *t) {}
static const struct xdg_toplevel_listener top_listener = { .configure = top_configure, .close = top_close };
static void enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) { entered = serial; inside = true; }
static void leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s) { inside = false; }
static void motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {}
static void button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st) {}
static void axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) {}
static const struct wl_pointer_listener pointer_listener = { .enter = enter, .leave = leave, .motion = motion, .button = button, .axis = axis };

static bool join(void)
{
	compositor = NULL;
	if (!(display = wl_display_connect(NULL)))
		return false;
	wl_registry_add_listener(wl_display_get_registry(display), &registry_listener, NULL);
	return wl_display_roundtrip(display) >= 0 && compositor && shm && seat && shell;
}
static int file(size_t size) { int fd = memfd_create("shm-test", 0); if (ftruncate(fd, size)) exit(1); return fd; }
static struct wl_surface *cursor(struct wl_buffer *b)
{
	struct wl_surface *s = wl_compositor_create_surface(compositor);

	wl_surface_attach(s, b, 0, 0); wl_surface_damage_buffer(s, 0, 0, 24, 24); wl_surface_commit(s);
	return s;
}
// a mistake ends the program that made it, with that error, and nobody else
static void mistake(const char *what, int32_t offset, int32_t w, int32_t h, int32_t stride, int32_t size)
{
	char text[200];

	if (!join()) { say(false, what); return; }
	wl_shm_pool_create_buffer(wl_shm_create_pool(shm, file(4096), size), offset, w, h, stride, WL_SHM_FORMAT_ARGB8888);
	bool refused = wl_display_roundtrip(display) < 0 && wl_display_get_error(display) == EPROTO;
	wl_display_disconnect(display);
	bool lives = join();
	if (lives) wl_display_disconnect(display);
	snprintf(text, sizeof(text), "%s is refused%s", what, lives ? "" : ", but the compositor is gone");
	say(refused && lives, text);
}

int main(int argc, char **argv)
{
	if (argc > 1) { mistake("a buffer larger than its pool", 0, 100, 100, 400, 4096); sleep(30); return 0; }
	if (!join()) { say(false, "a compositor"); return 1; }
	xdg_wm_base_add_listener(shell, &shell_listener, NULL);
	struct wl_pointer *pointer = wl_seat_get_pointer(seat);
	wl_pointer_add_listener(pointer, &pointer_listener, NULL);
	window = wl_compositor_create_surface(compositor);
	struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(shell, window);
	xdg_surface_add_listener(xs, &xdg_surface_listener, NULL);
	struct xdg_toplevel *top = xdg_surface_get_toplevel(xs);
	xdg_toplevel_add_listener(top, &top_listener, NULL); xdg_toplevel_set_title(top, "shm");
	wl_surface_commit(window);
	while (!configured && wl_display_dispatch(display) >= 0);
	int W = 900, H = 600, fd = file(W * H * 4);
	uint32_t *p = mmap(NULL, W * H * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	for (int i = 0; i < W * H; i++) p[i] = 0xff3366aa;
	struct wl_buffer *big = wl_shm_pool_create_buffer(wl_shm_create_pool(shm, fd, W * H * 4), 0, W, H, W * 4, WL_SHM_FORMAT_XRGB8888);
	wl_surface_attach(window, big, 0, 0); wl_surface_damage_buffer(window, 0, 0, W, H); wl_surface_commit(window); wl_display_flush(display);
	printf("window\n"); fflush(stdout);
	for (time_t end = time(NULL) + 15; !inside && time(NULL) < end; ) {
		struct pollfd f = { wl_display_get_fd(display), POLLIN, 0 };
		wl_display_dispatch_pending(display); wl_display_flush(display);
		if (poll(&f, 1, 200) > 0 && wl_display_dispatch(display) < 0) break;
	}
	say(inside, "the pointer is over the window");

	// the cursors of winit and others: one pool that grows with each picture, on one surface that takes up earlier ones again.
	// something else is mapped in between, so the pool cannot grow where it is
	int cfd = file(4096); struct wl_shm_pool *pool = wl_shm_create_pool(shm, cfd, 4096); struct wl_buffer *c[40]; size_t size = 0;
	struct wl_surface *shape = wl_compositor_create_surface(compositor);
	for (int i = 0; i < 40; i++) {
		size += 24 * 24 * 4 * 16;
		if (ftruncate(cfd, size)) return 1;
		uint32_t *m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, cfd, 0), *mine = m + (size / 4 - 24 * 24);
		for (int k = 0; k < 24 * 24; k++) mine[k] = i == 0 ? 0xffff0000 : 0xff00ff00;
		munmap(m, size);
		wl_shm_pool_resize(pool, size);
		c[i] = wl_shm_pool_create_buffer(pool, size - 24 * 24 * 4, 24, 24, 24 * 4, WL_SHM_FORMAT_ARGB8888);
		wl_shm_create_pool(shm, file(65536), 65536);
		for (int k = i; k >= 0; k -= i ? i : 1) {
			wl_surface_attach(shape, c[k], 0, 0); wl_surface_damage_buffer(shape, 0, 0, 24, 24); wl_surface_commit(shape);
			wl_pointer_set_cursor(pointer, entered, shape, 0, 0);
			if (wl_display_roundtrip(display) < 0) break;
		}
	}
	say(wl_display_roundtrip(display) >= 0, "a cursor from before its pool grew can be shown again");
	if (wl_display_get_error(display)) return 1;
	printf("red\n"); fflush(stdout); sleep(2);

	// the file cut short under a window and a cursor
	struct wl_surface *cut = cursor(wl_shm_pool_create_buffer(wl_shm_create_pool(shm, cfd, size), 0, 24, 24, 96, WL_SHM_FORMAT_ARGB8888));
	wl_display_roundtrip(display);
	if (ftruncate(fd, 0) || ftruncate(cfd, 0)) return 1;
	wl_pointer_set_cursor(pointer, entered, cut, 0, 0);
	wl_surface_attach(window, big, 0, 0); wl_surface_damage_buffer(window, 0, 0, W, H); wl_surface_commit(window);
	bool alive = wl_display_roundtrip(display) >= 0; sleep(1); alive = alive && wl_display_roundtrip(display) >= 0;
	say(alive, "memory taken away while it is shown does no harm");
	wl_display_disconnect(display);

	mistake("a buffer larger than its pool", 0, 100, 100, 400, 4096);
	mistake("a buffer beyond the end", 4000, 10, 10, 40, 4096);
	mistake("a stride shorter than the row", 0, 100, 4, 100, 4096);
	mistake("a negative width", 0, -10, 10, 40, 4096);
	mistake("sizes that overflow", 0, 1, 0x40000000, 0x7ffffffc, 4096);
	mistake("an empty pool", 0, 1, 1, 4, 0);
	printf(failed ? "FAILED\n" : "ALL PASSED\n"); fflush(stdout);
	return failed;
}
