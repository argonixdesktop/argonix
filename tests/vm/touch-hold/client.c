// a window that writes down what fingers and the pointer do on it. client touch|mouse FILE: with wl_touch or without
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
static struct wl_compositor *compositor; static struct wl_shm *shm; static struct xdg_wm_base *wm; static struct wl_seat *seat;
static struct wl_surface *surface; static struct wl_buffer *buffer; static FILE *out;
#define SAY(...) (fprintf(out, __VA_ARGS__), fflush(out))
static void global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    if (!strcmp(i, "wl_compositor")) compositor = wl_registry_bind(r, n, &wl_compositor_interface, 4);
    if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
    if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
    if (!strcmp(i, "wl_seat")) seat = wl_registry_bind(r, n, &wl_seat_interface, 5);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) {}
static void ping(void *d, struct xdg_wm_base *w, uint32_t s) { xdg_wm_base_pong(w, s); }
static void sconf(void *d, struct xdg_surface *x, uint32_t s) { xdg_surface_ack_configure(x, s); wl_surface_attach(surface, buffer, 0, 0); wl_surface_commit(surface); }
static void conf(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *s) {}
static void closed(void *d, struct xdg_toplevel *t) { exit(0); }
static void enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *f, wl_fixed_t x, wl_fixed_t y) {}
static void leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *f) {}
static void motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) { SAY("move "); }
static void button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st) { SAY("%s%s ", b == 0x110 ? "left" : b == 0x111 ? "right" : "other", st ? "+" : "-"); }
static void axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) {}
static void frame(void *d, struct wl_pointer *p) {} static void source(void *d, struct wl_pointer *p, uint32_t s) {}
static void stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) {} static void discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v) {}
static void down(void *d, struct wl_touch *w, uint32_t s, uint32_t t, struct wl_surface *f, int32_t i, wl_fixed_t x, wl_fixed_t y) { SAY("down "); }
static void up(void *d, struct wl_touch *w, uint32_t s, uint32_t t, int32_t i) { SAY("up "); }
static void slide(void *d, struct wl_touch *w, uint32_t t, int32_t i, wl_fixed_t x, wl_fixed_t y) { SAY("slide "); }
static void tframe(void *d, struct wl_touch *w) {} static void cancel(void *d, struct wl_touch *w) { SAY("cancel "); }
int main(int argc, char **argv) {
    static const struct wl_registry_listener rl = { global, gone }; static const struct xdg_wm_base_listener bl = { ping };
    static const struct xdg_surface_listener sl = { sconf }; static const struct xdg_toplevel_listener tl = { conf, closed };
    static const struct wl_pointer_listener pl = { enter, leave, motion, button, axis, frame, source, stop, discrete };
    static const struct wl_touch_listener hl = { down, up, slide, tframe, cancel };
    int fd = memfd_create("b", 0), size = 600 * 400 * 4; struct wl_display *display = wl_display_connect(NULL);
    if (argc < 3 || !display || !(out = fopen(argv[2], "a")) || ftruncate(fd, size)) return 1;
    wl_registry_add_listener(wl_display_get_registry(display), &rl, NULL); wl_display_roundtrip(display);
    xdg_wm_base_add_listener(wm, &bl, NULL); memset(mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0), 0x40, size);
    buffer = wl_shm_pool_create_buffer(wl_shm_create_pool(shm, fd, size), 0, 600, 400, 2400, WL_SHM_FORMAT_XRGB8888);
    surface = wl_compositor_create_surface(compositor); struct xdg_surface *x = xdg_wm_base_get_xdg_surface(wm, surface); struct xdg_toplevel *t = xdg_surface_get_toplevel(x);
    xdg_surface_add_listener(x, &sl, NULL); xdg_toplevel_add_listener(t, &tl, NULL); xdg_toplevel_set_app_id(t, argv[1]); wl_surface_commit(surface);
    wl_pointer_add_listener(wl_seat_get_pointer(seat), &pl, NULL);
    if (!strcmp(argv[1], "touch")) wl_touch_add_listener(wl_seat_get_touch(seat), &hl, NULL);
    while (wl_display_dispatch(display) >= 0) ;
    return 0;
}
