// fetch.c DRAWS SHOWS CARD - what one GPU draws arrives in the buffers of another card's display, by the card fetching it and by
// the CPU bringing it: every pixel, with parts that change at random, and what a frame costs. Off screen, no mode is set.
// DRAWS and SHOWS are render nodes, CARD is the card of SHOWS
#include <fcntl.h>
#include <pixman.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wld/drm.h>
#include <wld/wld.h>
#define W 1920
#define H 1080
static uint32_t want[W * H], got[W * H];

static double ms(clockid_t c) { struct timespec t; clock_gettime(c, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static void wait_for(int fd) { if (fd >= 0) { struct pollfd p = { fd, POLLIN, 0 }; poll(&p, 1, 2000); close(fd); } }

// what the display would read, through its own GPU
static int wrong(struct wld_renderer *own, struct wld_context *context, struct wld_buffer *shown)
{
    union wld_object fd, layout, memory;
    if (wld_export(shown, WLD_DRM_OBJECT_MEMORY, &memory)) {
        for (int y = 0; y < H; y++) memcpy(got + y * W, (char *)memory.ptr + y * shown->pitch, W * 4);
    } else {
        if (!wld_export(shown, WLD_DRM_OBJECT_PRIME_FD, &fd) || !wld_export(shown, WLD_DRM_OBJECT_MODIFIER, &layout)) return -1;
        struct wld_buffer *in = wld_gl_import_dmabuf(own, fd.i, W, H, WLD_FORMAT_XRGB8888, shown->pitch, 0, *(uint64_t *)layout.ptr);
        wld_drm_set_scanout(context, WLD_DRM_SCANOUT_GPU);
        struct wld_buffer *to = wld_create_buffer(context, W, H, WLD_FORMAT_XRGB8888, WLD_DRM_FLAG_SCANOUT);
        if (!in || !to || !wld_set_target_buffer(own, to)) return -1;
        wld_copy_rectangle(own, in, 0, 0, 0, 0, W, H);
        if (!wld_gl_read_target(own, to, 0, 0, W, H, got, W * 4)) return -1;
        wld_buffer_unreference(in); wld_buffer_unreference(to);
        wld_set_target_buffer(own, NULL);
    }
    int bad = 0;
    for (int i = 0; i < W * H; i++) bad += ((want[i] ^ got[i]) & 0xffffff) != 0;
    return bad;
}

static struct wld_buffer *shown;
static struct wld_surface *surface;
static void frame(struct wld_renderer *r, const pixman_box32_t *b, int n, uint32_t color, bool remember)
{
    pixman_region32_t changed;
    pixman_region32_init(&changed);
    for (int i = 0; i < n; i++) pixman_region32_union_rect(&changed, &changed, b[i].x1, b[i].y1, b[i].x2 - b[i].x1, b[i].y2 - b[i].y1);
    pixman_region32_t *all = wld_surface_damage(surface, &changed), total;
    // the parts a buffer missed are drawn again, in the colours they have by now
    pixman_region32_init(&total); pixman_region32_copy(&total, all);
    static struct { pixman_box32_t b; uint32_t c; } past[4096]; static int count;
    if (n == 1 && b->x2 - b->x1 == W && b->y2 - b->y1 == H) count = 0;
    for (int i = 0; i < n && count < 4096; i++) { past[count].b = b[i]; past[count++].c = color + i * 0x1f3b; }
    wld_gl_set_fenced(r, true);
    wld_set_target_surface(r, surface);
    for (int i = 0; i < count; i++) {
        pixman_region32_t part;
        pixman_region32_init_rect(&part, past[i].b.x1, past[i].b.y1, past[i].b.x2 - past[i].b.x1, past[i].b.y2 - past[i].b.y1);
        pixman_region32_intersect(&part, &part, &total);
        wld_fill_region(r, past[i].c | 0xff000000, &part);
        pixman_region32_fini(&part);
        if (remember && i >= count - n)
            for (int y = past[i].b.y1; y < past[i].b.y2; y++) for (int x = past[i].b.x1; x < past[i].b.x2; x++) want[y * W + x] = past[i].c;
    }
    wld_gl_set_changed(r, surface, &changed);
    wld_flush(r);
    wld_gl_set_changed(r, NULL, NULL);
    int fence = wld_gl_fence(r);
    wld_gl_set_fenced(r, false);
    struct wld_buffer *next = wld_surface_take(surface);
    wait_for(fence);
    if (shown) wld_surface_release(surface, shown);
    shown = next;
    pixman_region32_fini(&changed); pixman_region32_fini(&total);
}

int main(int c, char **v)
{
    struct wld_renderer *r = wld_gl_create_renderer_on(v[1]), *own = wld_gl_create_renderer_on(v[2]);
    int fail = 0;
    if (!r || !own) { puts("FAIL: no renderer"); return 1; }
    for (int way = 0; way < 2; way++) {
        const char *name = way ? "the card fetches" : "the CPU brings";
        struct wld_context *context = wld_drm_create_context(open(v[3], O_RDWR | O_CLOEXEC));
        double t = ms(CLOCK_MONOTONIC);
        if (way && !wld_gl_fetches(r, v[2])) { printf("SKIP: %s cannot fetch\n", v[2]); break; }
        if (way) printf("  its GPU opened in %.0f ms\n", ms(CLOCK_MONOTONIC) - t);
        if (!wld_drm_set_scanout(context, way ? WLD_DRM_SCANOUT_FETCHED : WLD_DRM_SCANOUT_FOREIGN)) { puts("FAIL: no such buffers"); return 1; }
        surface = wld_create_surface(context, W, H, WLD_FORMAT_XRGB8888, WLD_DRM_FLAG_SCANOUT); shown = NULL;
        pixman_box32_t whole = { 0, 0, W, H }, b[6];
        int bad = 0, frames = 0;
        srand(7);
        frame(r, &whole, 1, 0x204060, true);
        for (int i = 0; i < 80; i++, frames++) {
            int n = 1 + rand() % 6;
            for (int k = 0; k < n; k++) { b[k].x1 = rand() % (W - 1); b[k].y1 = rand() % (H - 1); b[k].x2 = b[k].x1 + 1 + rand() % (W - b[k].x1); b[k].y2 = b[k].y1 + 1 + rand() % (H - b[k].y1); }
            frame(r, b, n, rand() & 0xffffff, true);
            if (i % 8 == 7 || i < 4) { int w = wrong(own, context, shown); if (w) { printf("  frame %d: %d wrong\n", i, w); bad++; }
                wld_drm_set_scanout(context, way ? WLD_DRM_SCANOUT_FETCHED : WLD_DRM_SCANOUT_FOREIGN); }
        }
        if (wld_gl_failed(r) || (way && !wld_gl_fetches(r, v[2]))) bad++;
        printf("%s: %s, %d frames of random parts\n", bad ? "FAIL" : "PASS", name, frames); fail |= bad != 0;
        // a film: 1280x720 in a window, and the whole screen
        pixman_box32_t film[2] = { { 300, 200, 1580, 920 }, whole };
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < 4; i++) frame(r, &whole, 1, 0x102030, false);
            double cpu = ms(CLOCK_PROCESS_CPUTIME_ID), took = 0;
            for (int i = 0; i < 90; i++) { double at = ms(CLOCK_MONOTONIC); frame(r, &film[k], 1, i * 0x10204, false); took += ms(CLOCK_MONOTONIC) - at; usleep(8000); }
            printf("  %s, %s: %.2f ms of processor a frame, there after %.2f ms\n", name, k ? "whole screen" : "1280x720", (ms(CLOCK_PROCESS_CPUTIME_ID) - cpu) / 90, took / 90);
        }
        wld_surface_release(surface, shown);
        wld_destroy_surface(surface);
        if (way) {
            wld_gl_stop_fetching(v[2]);
            bool again = wld_gl_fetches(r, v[2]);
            printf("%s: let go and opened again\n", again ? "PASS" : "FAIL"); fail |= !again;
            wld_gl_stop_fetching(v[2]);
        }
        wld_destroy_context(context);
    }
    wld_destroy_renderer(r);
    return fail;
}
