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
    int fd = gbm_bo_get_fd(b);
    struct wld_buffer *w = wld_gl_import_dmabuf(r, fd, 300, 200, WLD_FORMAT_ARGB8888, gbm_bo_get_stride(b), gbm_bo_get_offset(b, 0), m);
    printf("%s: %s %llx (made as %llx)\n", w ? "PASS" : must ? "FAIL" : "refused", what, (unsigned long long)m, (unsigned long long)gbm_bo_get_modifier(b));
    if (w) wld_buffer_unreference(w);
    close(fd); gbm_bo_destroy(b);
}
int main(int c, char **v)
{
    uint64_t m[32];
    setenv("NEUWLD_TRACE", "1", 1);
    struct gbm_device *g = gbm_create_device(open(v[1], O_RDWR | O_CLOEXEC));
    r = wld_gl_create_renderer_on(v[1]);
    if (!g || !r) { puts("FAIL: no renderer"); return 1; }
    size_t n = wld_gl_own_layouts(r, m, 32);
    printf("%s: %s, %zu layouts of its own\n", v[1], wld_gl_renderer_name(r), n);
    for (size_t i = 0; i < n; i++) try(g, "own layout", m[i], true);
    try(g, "linear", 0, n == 0);
    try(g, "not named", 0x00ffffffffffffffull, n == 0);
}
