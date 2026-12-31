// a program with a title bar of its own, or with the desktop's: NAME WIDTH HEIGHT [strip]. "grow W H" on stdin makes it larger by itself. Written for run.sh here
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "decoration.h"
static struct zxdg_decoration_manager_v1 *decorations;
static struct wl_compositor *compositor; static struct wl_shm *shm; static struct xdg_wm_base *wm; static struct wl_surface *s; static struct xdg_toplevel *t;
static int W = 500, H = 400, w, h; static bool dirty;
static void name(void *d, struct wl_output *o, const char *n) { wl_output_set_user_data(o, strdup(n)); }
static void nop() {}
static const struct wl_output_listener ol = { (void *)nop, (void *)nop, (void *)nop, (void *)nop, name, (void *)nop };
static void global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    if (!strcmp(i, "wl_compositor")) compositor = wl_registry_bind(r, n, &wl_compositor_interface, 4);
    if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
    if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
    if (!strcmp(i, "zxdg_decoration_manager_v1")) decorations = wl_registry_bind(r, n, &zxdg_decoration_manager_v1_interface, 1);
    if (!strcmp(i, "wl_output")) wl_output_add_listener(wl_registry_bind(r, n, &wl_output_interface, 4), &ol, NULL);
}
static void ping(void *d, struct xdg_wm_base *b, uint32_t n) { xdg_wm_base_pong(b, n); }
static void ack(void *d, struct xdg_surface *x, uint32_t n) { xdg_surface_ack_configure(x, n); dirty = true; }
static void conf(void *d, struct xdg_toplevel *x, int32_t a, int32_t b, struct wl_array *l) { w = a ? a : W; h = b ? b : H; }
static void closed(void *d, struct xdg_toplevel *x) { exit(0); }
static void enter(void *d, struct wl_surface *x, struct wl_output *o) { printf("on %s\n", (char *)wl_output_get_user_data(o)); fflush(stdout); }
static void leave(void *d, struct wl_surface *x, struct wl_output *o) { printf("off %s\n", (char *)wl_output_get_user_data(o)); fflush(stdout); }
static void paint(void) {
    int fd = memfd_create("b", 0); size_t z = (size_t)w * h * 4; if (ftruncate(fd, z)) exit(1);
    uint32_t *m = mmap(NULL, z, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); for (int i = 0; i < w * h; i++) m[i] = 0x20a040; munmap(m, z);
    struct wl_shm_pool *o = wl_shm_create_pool(shm, fd, z); wl_surface_attach(s, wl_shm_pool_create_buffer(o, 0, w, h, w * 4, WL_SHM_FORMAT_XRGB8888), 0, 0);
    wl_shm_pool_destroy(o); close(fd); wl_surface_damage(s, 0, 0, w, h); wl_surface_commit(s); printf("size %d %d\n", w, h); fflush(stdout); dirty = false;
}
int main(int c, char **v) {
    static const struct wl_registry_listener rl = { global, (void *)nop }; static const struct xdg_wm_base_listener bl = { ping }; static const struct xdg_surface_listener sl = { ack };
    static const struct xdg_toplevel_listener tl = { conf, closed }; static const struct wl_surface_listener el = { enter, leave };
    struct wl_display *d = wl_display_connect(NULL); if (!d) return 1;
    wl_registry_add_listener(wl_display_get_registry(d), &rl, NULL); wl_display_roundtrip(d); wl_display_roundtrip(d); xdg_wm_base_add_listener(wm, &bl, NULL);
    s = wl_compositor_create_surface(compositor); wl_surface_add_listener(s, &el, NULL); struct xdg_surface *x = xdg_wm_base_get_xdg_surface(wm, s); t = xdg_surface_get_toplevel(x);
    xdg_surface_add_listener(x, &sl, NULL); xdg_toplevel_add_listener(t, &tl, NULL); xdg_toplevel_set_app_id(t, v[1]); W = atoi(v[2]); H = atoi(v[3]); xdg_toplevel_set_title(t, v[1]);
    if (c > 4) zxdg_toplevel_decoration_v1_set_mode(zxdg_decoration_manager_v1_get_toplevel_decoration(decorations, t), ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    wl_surface_commit(s);
    struct pollfd p[2] = { { wl_display_get_fd(d), POLLIN }, { 0, POLLIN } };
    for (;;) {
        wl_display_dispatch_pending(d); if (dirty) paint(); wl_display_flush(d);
        if (poll(p, 2, -1) < 0) return 1;
        if (p[0].revents && wl_display_dispatch(d) < 0) return 1;
        if (p[1].revents) { char l[32]; if (!fgets(l, sizeof l, stdin)) return 0; if (sscanf(l, "grow %d %d", &w, &h) == 2) W = w, H = h, paint(); }
    }
}
