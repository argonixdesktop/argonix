// A program of Android as Waydroid shows it: clear over the whole display, its window is where it takes the pointer. It hears its size
// through the socket of argonix-android. NAME WIDTH HEIGHT X Y MILLISECONDS [anew]: how long it takes to draw a size, and whether it makes its
// window anew for that, which then covers the whole display at first. SIGUSR1 has it do so by itself. Written for run.sh here
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
static struct wl_display *d; static struct wl_compositor *compositor; static struct wl_shm *shm; static struct xdg_wm_base *wm;
static struct wl_surface *s; static struct xdg_surface *x; static struct xdg_toplevel *t;
static bool painted;
static int DW, DH, w, h, px, py; static bool ready; static char id[200];
static void nop() {}
// Waydroid hangs when it hears this while it makes a window
static void enter(void *a, struct wl_keyboard *k, uint32_t n, struct wl_surface *f, struct wl_array *l) { printf(f == s && !painted ? "focus early\n" : "focus\n"); fflush(stdout); }
static void keymap(void *a, struct wl_keyboard *k, uint32_t f, int32_t fd, uint32_t n) { close(fd); }
static const struct wl_keyboard_listener kl = { keymap, enter, (void *)nop, (void *)nop, (void *)nop, (void *)nop };
static void global(void *a, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    if (!strcmp(i, "wl_compositor")) compositor = wl_registry_bind(r, n, &wl_compositor_interface, 4);
    if (!strcmp(i, "wl_seat")) wl_keyboard_add_listener(wl_seat_get_keyboard(wl_registry_bind(r, n, &wl_seat_interface, 4)), &kl, NULL);
    if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
    if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
}
static void ping(void *a, struct xdg_wm_base *b, uint32_t n) { xdg_wm_base_pong(b, n); }
static void ack(void *a, struct xdg_surface *y, uint32_t n) { xdg_surface_ack_configure(y, n); ready = true; }
static void conf(void *a, struct xdg_toplevel *y, int32_t b, int32_t c, struct wl_array *l) { if (b && c) DW = b, DH = c; }
static void closed(void *a, struct xdg_toplevel *y) { exit(0); }
static volatile sig_atomic_t again; static void usr(int n) { again = 1; }
static int min(int a, int b) { return a < b ? a : b; }
// the window at px, py, its first line the title bar
static void paint(bool whole) {
    painted = true;
    int fd = memfd_create("b", 0); size_t z = (size_t)DW * DH * 4; if (ftruncate(fd, z)) exit(1);
    uint32_t *m = mmap(NULL, z, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    for (int i = py; i < min(py + h, DH); i++) for (int j = px; j < min(px + w, DW); j++) m[i * DW + j] = i == py ? 0xffff0000 : 0xff20a040;
    munmap(m, z); struct wl_shm_pool *o = wl_shm_create_pool(shm, fd, z); wl_surface_attach(s, wl_shm_pool_create_buffer(o, 0, DW, DH, DW * 4, WL_SHM_FORMAT_ARGB8888), 0, 0); wl_shm_pool_destroy(o); close(fd);
    struct wl_region *r = wl_compositor_create_region(compositor); int l = px - 15, u = py - 15;
    if (whole) wl_region_add(r, 0, 0, DW, DH); else wl_region_add(r, l, u, min(px + w + 15, DW) - l, min(py + h + 15, DH) - u);
    wl_surface_set_input_region(s, r); wl_region_destroy(r); wl_surface_damage(s, 0, 0, DW, DH); wl_surface_commit(s); wl_display_flush(d);
}
static void make(void) {
    static const struct xdg_surface_listener sl = { ack }; static const struct xdg_toplevel_listener tl = { conf, closed };
    s = wl_compositor_create_surface(compositor); x = xdg_wm_base_get_xdg_surface(wm, s); t = xdg_surface_get_toplevel(x); xdg_surface_add_listener(x, &sl, NULL); xdg_toplevel_add_listener(t, &tl, NULL);
    xdg_toplevel_set_app_id(t, id); xdg_toplevel_set_title(t, id); xdg_toplevel_set_maximized(t); ready = painted = false; wl_surface_commit(s); while (!ready) if (wl_display_dispatch(d) < 0) exit(1);
    wl_display_roundtrip(d);
}
int main(int c, char **v) {
    static const struct wl_registry_listener rl = { global, (void *)nop }; static const struct xdg_wm_base_listener bl = { ping };
    struct sockaddr_un a = { .sun_family = AF_UNIX, .sun_path = "/run/argonix-android/windows" }; int q = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0), slow = atoi(v[6]); bool anew = c > 7;
    struct sigaction sa = { .sa_handler = usr }; sigaction(SIGUSR1, &sa, NULL); unlink(a.sun_path); if (bind(q, (void *)&a, sizeof a)) return perror("bind"), 1; chmod(a.sun_path, 0666);
    snprintf(id, sizeof id, "waydroid.%s", v[1]); w = atoi(v[2]); h = atoi(v[3]); px = atoi(v[4]); py = atoi(v[5]);
    if (!(d = wl_display_connect(NULL))) return 1; wl_registry_add_listener(wl_display_get_registry(d), &rl, NULL); wl_display_roundtrip(d); xdg_wm_base_add_listener(wm, &bl, NULL); make(); paint(false);
    for (struct pollfd p[2] = { { wl_display_get_fd(d), POLLIN }, { q, POLLIN } };;) {
        wl_display_dispatch_pending(d); wl_display_flush(d); if (again) { again = 0; xdg_toplevel_destroy(t); xdg_surface_destroy(x); wl_surface_destroy(s); make(); paint(true); usleep(150000); paint(false); continue; }
        if (poll(p, 2, -1) < 0) { if (again) continue; return 1; }
        if (p[0].revents && wl_display_dispatch(d) < 0) return 1;
        if (p[1].revents) {
            char l[400], n[300]; ssize_t k = recv(q, l, sizeof l - 1, 0); int a1, b1, c1, d1; if (k <= 0) continue; l[k] = 0; printf("%s\n", l); fflush(stdout);
            if (sscanf(l, "place %299s %d %d %d %d", n, &a1, &b1, &c1, &d1) != 5 || strcmp(n, v[1])) continue;
            bool other = a1 != w || b1 != h; w = a1; h = b1; px = c1; py = d1; if (other) usleep(slow * 1000);
            if (other && anew) { xdg_toplevel_destroy(t); xdg_surface_destroy(x); wl_surface_destroy(s); make(); paint(true); usleep(150000); }
            paint(false);
        }
    }
}
