// a maximized window that opens menus at its edges and looks where they are put. Written for run.sh here
#include <linux/input-event-codes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
static struct wl_compositor *compositor; static struct wl_shm *shm; static struct xdg_wm_base *wm; static struct wl_display *display;
static int W, H, px, py, pw, ph; static bool told;
static void global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    if (!strcmp(i, "wl_compositor")) compositor = wl_registry_bind(r, n, &wl_compositor_interface, 4);
    if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
    if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) {}
static void ping(void *d, struct xdg_wm_base *w, uint32_t s) { xdg_wm_base_pong(w, s); }
static void ack(void *d, struct xdg_surface *x, uint32_t s) { xdg_surface_ack_configure(x, s); told = true; }
static void conf(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *s) { if (w && h) W = w, H = h; }
static void closed(void *d, struct xdg_toplevel *t) { exit(0); }
static void pconf(void *d, struct xdg_popup *p, int32_t x, int32_t y, int32_t w, int32_t h) { px = x; py = y; pw = w; ph = h; }
static void pdone(void *d, struct xdg_popup *p) {}
static const struct xdg_surface_listener sl = { ack }; static const struct xdg_popup_listener pl = { pconf, pdone };
static void paint(struct wl_surface *s, int w, int h, uint32_t c, int sx, int sy) {
    int fd = memfd_create("b", 0); size_t z = (size_t)w * h * 4; if (ftruncate(fd, z)) exit(1);
    uint32_t *m = mmap(NULL, z, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); for (int i = 0; i < w * h; i++) m[i] = i % w < sx || i % w >= w - sx || i / w < sy || i / w >= h - sy ? 0xc02020 : c;
    munmap(m, z);
    struct wl_shm_pool *o = wl_shm_create_pool(shm, fd, z); wl_surface_attach(s, wl_shm_pool_create_buffer(o, 0, w, h, w * 4, WL_SHM_FORMAT_XRGB8888), 0, 0);
    wl_shm_pool_destroy(o); close(fd); wl_surface_damage(s, 0, 0, w, h); wl_surface_commit(s);
}
enum { FX = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X, FY = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y, SX = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X,
       SY = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y, RY = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y };
// the shadow around a menu, red here
enum { SHX = 24, SHY = 12 };
struct menu { struct wl_surface *s; struct xdg_surface *x; struct xdg_popup *p; };
// a menu of w by h that opens to the lower right of a place, or beside a box like a submenu
static struct menu open_menu(struct xdg_surface *parent, int x, int y, int aw, int ah, int anchor, int w, int h, uint32_t how, uint32_t colour) {
    struct xdg_positioner *o = xdg_wm_base_create_positioner(wm); struct menu m;
    xdg_positioner_set_size(o, w, h); xdg_positioner_set_anchor_rect(o, x, y, aw, ah); xdg_positioner_set_anchor(o, anchor);
    xdg_positioner_set_gravity(o, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT); xdg_positioner_set_constraint_adjustment(o, how);
    m.s = wl_compositor_create_surface(compositor); m.x = xdg_wm_base_get_xdg_surface(wm, m.s); m.p = xdg_surface_get_popup(m.x, parent, o);
    xdg_surface_add_listener(m.x, &sl, NULL); xdg_popup_add_listener(m.p, &pl, NULL); told = false; wl_surface_commit(m.s);
    while (!told && wl_display_dispatch(display) >= 0) ;
    xdg_surface_set_window_geometry(m.x, SHX, SHY, pw, ph); paint(m.s, pw + 2 * SHX, ph + 2 * SHY, colour, SHX, SHY); wl_display_roundtrip(display); xdg_positioner_destroy(o); return m;
}
static void shut(struct menu m) { xdg_popup_destroy(m.p); xdg_surface_destroy(m.x); wl_surface_destroy(m.s); wl_display_roundtrip(display); }
static void is(const char *what, int x, int y, int w, int h) {
    bool ok = px == x && py == y && pw == w && ph == h;
    printf("%s: %s", ok ? "PASS" : "FAIL", what); if (!ok) printf(", at %d %d size %d %d and not %d %d size %d %d", px, py, pw, ph, x, y, w, h); puts(""); fflush(stdout);
}
int main(void) {
    static const struct wl_registry_listener rl = { global, gone }; static const struct xdg_wm_base_listener bl = { ping }; static const struct xdg_toplevel_listener tl = { conf, closed };
    if (!(display = wl_display_connect(NULL))) return 1;
    wl_registry_add_listener(wl_display_get_registry(display), &rl, NULL); wl_display_roundtrip(display); xdg_wm_base_add_listener(wm, &bl, NULL);
    struct wl_surface *s = wl_compositor_create_surface(compositor); struct xdg_surface *x = xdg_wm_base_get_xdg_surface(wm, s); struct xdg_toplevel *t = xdg_surface_get_toplevel(x);
    xdg_surface_add_listener(x, &sl, NULL); xdg_toplevel_add_listener(t, &tl, NULL); xdg_toplevel_set_app_id(t, "menus"); xdg_toplevel_set_maximized(t); wl_surface_commit(s);
    while (!told && wl_display_dispatch(display) >= 0) ;
    paint(s, W ? W : 800, H ? H : 600, 0x404040, 0, 0); 
    for (int i = 0; i < 20; i++) { wl_display_roundtrip(display); usleep(50000); }
    paint(s, W, H, 0x404040, 0, 0); wl_display_roundtrip(display); usleep(300000); printf("the window is %d by %d\n", W, H);
    const int TL = XDG_POSITIONER_ANCHOR_TOP_LEFT, TR = XDG_POSITIONER_ANCHOR_TOP_RIGHT, all = FX | FY | SX | SY; struct menu m, n;
#define AT(ax, ay, w, h, how) m = open_menu(x, ax, ay, 1, 1, TL, w, h, how, 0x2060c0)
    AT(300, 200, 260, 400, all); is("with room it opens where it was asked to", 300, 200, 260, 400); shut(m);
    AT(300, H - 60, 260, 400, all); is("at the bottom it opens upwards", 300, H - 59 - 400, 260, 400);
    fclose(fopen("/out/up.want", "w")); for (int i = 0; i < 60 && access("/out/up.png", F_OK); i++) usleep(100000);
    printf("expect 300 %d\n", H - 59);
    shut(m);
    AT(W - 40, 200, 260, 400, all); is("at the right edge it opens to the left", W - 39 - 260, 200, 260, 400); shut(m);
    AT(W - 40, H - 60, 260, 400, all); is("in the corner both", W - 39 - 260, H - 59 - 400, 260, 400); shut(m);
    AT(300, H - 60, 260, 400, SX | SY); is("one that may only move ends at the bottom", 300, H - 400, 260, 400); shut(m);
    AT(300, H / 2, 260, H - 100, all); is("one too tall for either side moves", 300, 100, 260, H - 100); shut(m);
    AT(300, H - 200, 260, 400, RY); is("one that may only shrink does", 300, H - 200, 260, 200); shut(m);
    AT(300, H - 60, 260, 400, 0); is("one that says nothing stays put", 300, H - 60, 260, 400); shut(m);
    // a submenu beside its menu at the right edge
    AT(W - 300, 200, 260, 400, all);
    n = open_menu(m.x, 0, 100, 260, 30, TR, 200, 300, all, 0x20c060); is("a submenu without room opens on the other side", -200, 100, 200, 300); shut(n); shut(m);
    // a window with a shadow around it: places are told from its inside
    xdg_surface_set_window_geometry(x, 20, 20, W - 40, H - 40); wl_surface_commit(s); wl_display_roundtrip(display);
    AT(300, 200, 260, 400, all); is("a shadow around the window changes nothing", 300, 200, 260, 400); shut(m);
    return 0;
}
