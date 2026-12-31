// layouts.c NODE - every layout offered to programs can be drawn from, on the GPU of that render node. Draws off screen
#include <fcntl.h>
#include <gbm.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <wld/wld.h>
static struct wld_renderer *r;
static void try(struct gbm_device *g, const char *what, uint64_t m, bool must)
{
    struct gbm_bo *b = m == 0x00ffffffffffffffull ? gbm_bo_create(g, 300, 200, GBM_FORMAT_ARGB8888, GBM_BO_USE_RENDERING)
                                                 : gbm_bo_create_with_modifiers2(g, 300, 200, GBM_FORMAT_ARGB8888, &m, 1, GBM_BO_USE_RENDERING);
    if (!b) { printf("skip: %s %llx is not made here\n", what, (unsigned long long)m); return; }
    struct wld_dmabuf_plane planes[WLD_DMABUF_MAX_PLANES];
    int count = gbm_bo_get_plane_count(b);
    for (int i = 0; i < count; i++) planes[i] = (struct wld_dmabuf_plane){ gbm_bo_get_fd_for_plane(b, i), gbm_bo_get_offset(b, i), gbm_bo_get_stride_for_plane(b, i) };
    struct wld_buffer *w = wld_gl_import_dmabuf(r, planes, count, 300, 200, WLD_FORMAT_ARGB8888, m);
    printf("%s: %s %llx (made as %llx)\n", w ? "PASS" : must ? "FAIL" : "refused", what, (unsigned long long)m, (unsigned long long)gbm_bo_get_modifier(b));
    if (w) wld_buffer_unreference(w);
    for (int i = 0; i < count; i++) close(planes[i].fd);
    gbm_bo_destroy(b);
}
int main(int c, char **v)
{
    uint64_t m[32];
    setenv("NEUWLD_TRACE", "1", 1);
    struct gbm_device *g = gbm_create_device(open(v[1], O_RDWR | O_CLOEXEC));
    r = wld_gl_create_renderer_on(v[1]);
    if (!g || !r) { puts("FAIL: no renderer"); return 1; }
    bool plain;
    size_t n = wld_gl_own_layouts(r, m, 31, &plain);
    printf("%s: %s, %zu layouts of its own, a plain one %s\n", v[1], wld_gl_renderer_name(r), n, plain ? "too" : "not");
    for (size_t i = 0; i < n; i++) try(g, "own layout", m[i], true);
    try(g, "linear", 0, plain);
    try(g, "not named", 0x00ffffffffffffffull, plain);
    if (!n) return 0;
    // the list neuswc sends, dmabuf_gl.c: linear is there for other GPUs, this one's own driver must not take it
    if (plain && n > 2) n = 2;
    m[n] = 0;
    for (int with = 0; with < 2; with++) {
        struct gbm_bo *b = gbm_bo_create_with_modifiers2(g, 1920, 1080, GBM_FORMAT_ARGB8888, m, n + with, GBM_BO_USE_RENDERING);
        uint64_t got = b ? gbm_bo_get_modifier(b) : 0;
        printf("%s: %s the plain one in the list its driver takes %llx\n", got ? "PASS" : "FAIL", with ? "with" : "without", (unsigned long long)got);
        if (b) gbm_bo_destroy(b);
    }
}
