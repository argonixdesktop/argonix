// client.c immed|create|leave - offers a picture nothing can be drawn from, as Steam did on NVIDIA. The desktop has to go on
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>
#include "dmabuf.h"
#include "xdg.h"
static struct zwp_linux_dmabuf_v1 *dmabuf; static struct wl_compositor *comp; static struct xdg_wm_base *wm; static int failed, made;
static void global(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v)
{
    if (!strcmp(i, "zwp_linux_dmabuf_v1")) dmabuf = wl_registry_bind(r, n, &zwp_linux_dmabuf_v1_interface, 3);
    if (!strcmp(i, "wl_compositor")) comp = wl_registry_bind(r, n, &wl_compositor_interface, 4);
    if (!strcmp(i, "xdg_wm_base")) wm = wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
}
static void gone(void *d, struct wl_registry *r, uint32_t n) {}
static void on_created(void *d, struct zwp_linux_buffer_params_v1 *p, struct wl_buffer *b) { made++; }
static void on_failed(void *d, struct zwp_linux_buffer_params_v1 *p) { failed++; }
static void configure(void *d, struct xdg_surface *s, uint32_t serial) { xdg_surface_ack_configure(s, serial); }
int main(int c, char **v)
{
    static const struct wl_registry_listener rl = { global, gone };
    static const struct zwp_linux_buffer_params_v1_listener pl = { on_created, on_failed };
    static const struct xdg_surface_listener sl = { configure };
    struct wl_display *d = wl_display_connect(NULL);
    wl_registry_add_listener(wl_display_get_registry(d), &rl, NULL); wl_display_roundtrip(d); wl_display_roundtrip(d);
    if (!dmabuf || !comp || !wm) { puts("FAIL: no dma-bufs here"); return 1; }
    struct zwp_linux_buffer_params_v1 *p = zwp_linux_dmabuf_v1_create_params(dmabuf);
    zwp_linux_buffer_params_v1_add_listener(p, &pl, NULL);
    zwp_linux_buffer_params_v1_add(p, open("/dev/null", O_RDWR), 0, 0, 1200, 0, 0);
    if (!strcmp(v[1], "create")) zwp_linux_buffer_params_v1_create(p, 300, 200, 0x34325241, 0);
    else {
        struct wl_buffer *b = zwp_linux_buffer_params_v1_create_immed(p, 300, 200, 0x34325241, 0);
        struct wl_surface *s = wl_compositor_create_surface(comp);
        struct xdg_surface *x = xdg_wm_base_get_xdg_surface(wm, s);
        xdg_surface_add_listener(x, &sl, NULL); xdg_surface_get_toplevel(x); wl_surface_commit(s);
        wl_display_roundtrip(d); wl_display_roundtrip(d);
        wl_surface_attach(s, b, 0, 0); wl_surface_damage(s, 0, 0, 300, 200); wl_surface_commit(s); wl_display_roundtrip(d);
        if (!strcmp(v[1], "immed")) { wl_buffer_destroy(b); wl_surface_commit(s); wl_display_roundtrip(d); }
    }
    int ok = wl_display_roundtrip(d) >= 0 && failed == 1 && !made;
    printf("%s: %s, told %d times that it failed\n", ok ? "PASS" : "FAIL", v[1], failed);
    return !ok;
}
