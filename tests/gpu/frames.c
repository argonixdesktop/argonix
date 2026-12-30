// frames.c CARD GPU [PICTURE] - a desktop as the compositor draws it, 1920 x 1080 with a wallpaper, windows with shadows and a
// blurred bar, into the buffers of CARD's display by GPU: what a frame costs, and the last one as a PPM to look at.
// Off screen, no mode is set and nothing is shown
#include <fcntl.h>
#include <pixman.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wld/drm.h>
#include <wld/wld.h>
enum { W = 1920, H = 1080, WW = 900, WH = 600, N = 240 };

static double ms(clockid_t c) { struct timespec t; clock_gettime(c, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int order(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static struct wld_buffer *painted(struct wld_context *c, struct wld_renderer *r, int w, int h, int kind)
{
	struct wld_buffer *b = wld_create_buffer(c, w, h, WLD_FORMAT_XRGB8888, WLD_FLAG_MAP), *mine;
	union wld_object o = { .i = -1 };
	if (!b || !wld_map(b)) return NULL;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			((uint32_t *)((uint8_t *)b->map + y * b->pitch))[x] = kind ? (y < 28 ? 0xffd8d8dc : (x / 8 + y / 16) % 7 ? 0xfffafafa : 0xff404048)
			    : 0xff000000 | (60 + x * 160 / w) << 16 | (90 + y * 60 / h) << 8 | (200 - x * 100 / w);
	wld_unmap(b);
	if (!wld_export(b, WLD_DRM_OBJECT_PRIME_FD, &o)) return NULL;
	mine = wld_gl_import_dmabuf(r, &(struct wld_dmabuf_plane){ .fd = o.i, .offset = 0, .pitch = b->pitch }, 1, w, h, 0x34325258, 0);
	close(o.i);
	return mine;
}

int main(int argc, char **argv)
{
	static double took[N];
	static uint32_t p[W * H];
	int fd = argc > 2 ? open(argv[1], O_RDWR | O_CLOEXEC) : -1, failed = 0;
	struct wld_context *c = fd >= 0 ? wld_drm_create_context(fd) : NULL;
	struct wld_renderer *r = c ? wld_gl_create_renderer_on(argv[2]) : NULL;
	struct wld_buffer *screen[2], *paper, *window;
	pixman_region32_t all, one, bar;
	if (!r || !wld_is_gl(r)) { printf("FAIL: no renderer on %s\n", argc > 2 ? argv[2] : "nothing"); return 1; }
	printf("drawn by %s\n", wld_gl_renderer_name(r));
	for (int i = 0; i < 2; i++) screen[i] = wld_create_buffer(c, W, H, WLD_FORMAT_XRGB8888, WLD_DRM_FLAG_SCANOUT);
	paper = painted(c, r, W, H, 0); window = painted(c, r, WW, WH, 1);
	if (!screen[0] || !screen[1] || !paper || !window) { printf("FAIL: no buffers\n"); return 1; }
	pixman_region32_init_rect(&all, 0, 0, W, H); pixman_region32_init_rect(&bar, 0, 0, W, 32); pixman_region32_init(&one);
	double cpu = ms(CLOCK_PROCESS_CPUTIME_ID);
	for (int i = 0; i < N; i++) {
		struct wld_buffer *s = screen[i & 1];
		double t = ms(CLOCK_MONOTONIC);
		pixman_region32_copy(&s->damage, &all);
		if (!wld_set_target_buffer(r, s)) { failed = 1; break; }
		wld_copy_region(r, paper, 0, 0, &all);
		for (int k = 0; k < 2; k++) {
			int x = 120 + k * 500 + i, y = 90 + k * 260;
			wld_draw_shadow(r, &all, x, y, WW, WH, 12, 40, 14, 110);
			pixman_region32_fini(&one); pixman_region32_init_rect(&one, 0, 0, WW, WH);
			wld_blend_region_rounded(r, window, x, y, &one, x, y, WW, WH, 12);
		}
		wld_blur_region(r, &bar, 20);
		wld_fill_region(r, 0x60606060, &bar);
		pixman_region32_fini(&one); pixman_region32_init_rect(&one, 560, 980, 800, 80);
		wld_blur_region_rounded(r, &one, 20, 560, 980, 800, 80, 20);
		wld_flush(r);
		took[i] = ms(CLOCK_MONOTONIC) - t;
	}
	cpu = ms(CLOCK_PROCESS_CPUTIME_ID) - cpu;
	qsort(took, N, sizeof(*took), order);
	printf("a whole frame: middle %.2f ms, 99 of 100 under %.2f ms, longest %.2f ms, processor %.2f ms\n", took[N / 2], took[N * 99 / 100], took[N - 1], cpu / N);
	failed |= wld_gl_failed(r) || !wld_gl_read_target(r, screen[(N - 1) & 1], 0, 0, W, H, p, W * 4);
	if (!failed && argc > 3) {
		FILE *f = fopen(argv[3], "w");
		if (!f) return 1;
		fprintf(f, "P6 %d %d 255\n", W, H);
		for (int i = 0; i < W * H; i++) { fputc(p[i] >> 16 & 255, f); fputc(p[i] >> 8 & 255, f); fputc(p[i] & 255, f); }
		fclose(f);
	}
	printf("%s: drawing on %s\n", failed ? "FAIL" : "PASS", argv[2]);
	return failed;
}
