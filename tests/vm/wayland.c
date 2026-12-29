// wayland.c - a window that asks to come to the front again, or that keeps the screen awake
// wayland activate: takes a token while it has the keyboard, starts foot over itself, then uses the token, and a made-up one
// wayland inhibit: a window with an idle inhibitor, for ten seconds
#define _GNU_SOURCE
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "idle-inhibit-unstable-v1-client-protocol.h"

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct xdg_wm_base *wm;
static struct xdg_activation_v1 *activation;
static struct zwp_idle_inhibit_manager_v1 *inhibit;
static struct wl_surface *surface;
static struct wl_buffer *buffer;
static int active, configured;
static char token[128];

static void global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v)
{
    if (!strcmp(i, "wl_compositor")) compositor = wl_registry_bind(r, name, &wl_compositor_interface, 4);
    if (!strcmp(i, "wl_shm")) shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
    if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
    if (!strcmp(i, "xdg_activation_v1")) activation = wl_registry_bind(r, name, &xdg_activation_v1_interface, 1);
    if (!strcmp(i, "zwp_idle_inhibit_manager_v1")) inhibit = wl_registry_bind(r, name, &zwp_idle_inhibit_manager_v1_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t name) {}
static void ping(void *d, struct xdg_wm_base *w, uint32_t s) { xdg_wm_base_pong(w, s); }
static void surface_configure(void *d, struct xdg_surface *x, uint32_t s)
{
    xdg_surface_ack_configure(x, s);
    if (!configured++) wl_surface_attach(surface, buffer, 0, 0);
    wl_surface_commit(surface);
}
static void configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *states)
{
    uint32_t *s;
    active = 0;
    wl_array_for_each(s, states) active |= *s == XDG_TOPLEVEL_STATE_ACTIVATED;
}
static void closed(void *d, struct xdg_toplevel *t) { exit(0); }
static void done(void *d, struct xdg_activation_token_v1 *t, const char *text) { snprintf(token, sizeof(token), "%s", text); }

static void run(int ms)
{
    while (ms > 0) {
        struct pollfd p = { wl_display_get_fd(display), POLLIN, 0 };
        wl_display_dispatch_pending(display);
        wl_display_flush(display);
        if (poll(&p, 1, 50) > 0 && wl_display_dispatch(display) < 0) { puts("disconnected"); exit(1); }
        ms -= 50;
    }
}

int main(int argc, char **argv)
{
    static const struct wl_registry_listener registry = { global, gone };
    static const struct xdg_wm_base_listener base = { ping };
    static const struct xdg_surface_listener surface_events = { surface_configure };
    static const struct xdg_toplevel_listener toplevel_events = { configure, closed };
    static const struct xdg_activation_token_v1_listener token_events = { done };
    int fd = memfd_create("b", 0), size = 300 * 200 * 4;

    setvbuf(stdout, NULL, _IOLBF, 0);
    display = wl_display_connect(NULL);
    if (!display) return 1;
    wl_registry_add_listener(wl_display_get_registry(display), &registry, NULL);
    wl_display_roundtrip(display);
    if (!activation || !inhibit) { puts("FAIL: globals missing"); return 1; }
    xdg_wm_base_add_listener(wm, &base, NULL);
    if (ftruncate(fd, size)) return 1;
    memset(mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0), 0x80, size);
    buffer = wl_shm_pool_create_buffer(wl_shm_create_pool(shm, fd, size), 0, 300, 200, 1200, WL_SHM_FORMAT_XRGB8888);
    surface = wl_compositor_create_surface(compositor);
    struct xdg_surface *x = xdg_wm_base_get_xdg_surface(wm, surface);
    struct xdg_toplevel *t = xdg_surface_get_toplevel(x);
    xdg_surface_add_listener(x, &surface_events, NULL);
    xdg_toplevel_add_listener(t, &toplevel_events, NULL);
    wl_surface_commit(surface);
    if (argc > 1 && !strcmp(argv[1], "inhibit")) {
        zwp_idle_inhibit_manager_v1_create_inhibitor(inhibit, surface);
        run(10000);
        return 0;
    }
    run(1000);
    printf("%s: new window has the keyboard\n", active ? "PASS" : "FAIL");
    struct xdg_activation_token_v1 *k = xdg_activation_v1_get_activation_token(activation);
    xdg_activation_token_v1_add_listener(k, &token_events, NULL);
    xdg_activation_token_v1_commit(k);
    run(300);
    if (fork() == 0) { execlp("foot", "foot", "sleep", "6", NULL); _exit(1); }
    run(2500);
    printf("%s: the window opened over it has it now\n", !active ? "PASS" : "FAIL");
    xdg_activation_v1_activate(activation, "made-up", surface);
    run(500);
    printf("%s: a made-up token does nothing\n", !active ? "PASS" : "FAIL");
    // asked for in the background
    char good[128]; strcpy(good, token);
    k = xdg_activation_v1_get_activation_token(activation);
    xdg_activation_token_v1_add_listener(k, &token_events, NULL);
    xdg_activation_token_v1_commit(k);
    run(300);
    xdg_activation_v1_activate(activation, token, surface);
    run(500);
    printf("%s: a token from the background does nothing\n", !active ? "PASS" : "FAIL");
    xdg_activation_v1_activate(activation, good, surface);
    run(500);
    printf("%s: the token brings it to the front\n", active ? "PASS" : "FAIL");
    return 0;
}
