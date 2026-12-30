// What the compositor does when it changes GPU, on this computer's real GPUs, without touching what the display shows:
// each renderer draws into buffers of the display's card, and what is really in them is read back past every cache of ours.
// usage: gpu_buffers CARD RENDERER...   a renderer is a render node, "soft" or "cpu"
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <pixman.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wld/drm.h>
#include <wld/wld.h>

enum { W = 640, H = 400 };
static int failed;

static void result(int ok, const char *who, const char *what) { printf("%s: %s: %s\n", ok ? "PASS" : "FAIL", who, what); failed |= !ok; }

static int prime(struct wld_buffer *b)
{
	union wld_object o = { .i = -1 };
	return wld_export(b, WLD_DRM_OBJECT_PRIME_FD, &o) ? o.i : -1;
}

// a pixel as the display would read it
static uint32_t seen(struct wld_buffer *b, int x, int y)
{
	int fd = prime(b);
	size_t size = (size_t)b->pitch * b->height;
	struct dma_buf_sync s = { DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ };
	uint8_t *p = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
	uint32_t v = 0xdeadbeef;
	if (p != MAP_FAILED) {
		ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
		v = *(uint32_t *)(p + (size_t)y * b->pitch + (size_t)x * 4) & 0xffffff;
		s.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
		ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
		munmap(p, size);
	}
	close(fd);
	return v;
}

static void damage(struct wld_buffer *b, int x, int y, int w, int h)
{
	pixman_region32_clear(&b->damage);
	pixman_region32_union_rect(&b->damage, &b->damage, x, y, w, h);
}

static struct wld_renderer *open_renderer(struct wld_context *c, const char *name)
{
	return strcmp(name, "cpu") == 0 ? wld_create_renderer(c) : wld_gl_create_renderer_on(name);
}

int main(int argc, char **argv)
{
	int fd = open(argv[1], O_RDWR | O_CLOEXEC);
	struct wld_context *c = wld_drm_create_context(fd);
	struct wld_buffer *screen = wld_create_buffer(c, W, H, WLD_FORMAT_XRGB8888, WLD_DRM_FLAG_SCANOUT);
	// a program's window, half red and half blue
	struct wld_buffer *source = wld_create_buffer(c, 64, 64, WLD_FORMAT_XRGB8888, WLD_FLAG_MAP), *window = NULL;
	if (!screen || !source || !wld_map(source)) { printf("FAIL: no buffers on %s\n", argv[1]); return 1; }
	for (int y = 0; y < 64; y++)
		for (int x = 0; x < 64; x++)
			((uint32_t *)((uint8_t *)source->map + y * source->pitch))[x] = y < 32 ? 0xffff0000 : 0xff0000ff;
	wld_unmap(source);

	for (int i = 2; i < argc; i++) {
		const char *who = argv[i];
		struct wld_renderer *r = open_renderer(c, who);
		uint32_t colour = 0xff102030 + 0x203010 * (uint32_t)i;
		if (!r) { result(0, who, "opens"); continue; }
		printf("%s is %s\n", who, wld_is_gl(r) ? wld_gl_renderer_name(r) : "pixman");
		if (!window) {
			int p = prime(source);
			window = wld_gl_import_dmabuf(r, &(struct wld_dmabuf_plane){ .fd = p, .offset = 0, .pitch = source->pitch }, 1, 64, 64, 0x34325258, 0);
			close(p);
			result(window != NULL, who, "takes a program's buffer");
			if (!window) { wld_destroy_renderer(r); continue; }
		}
		damage(screen, 0, 0, W, H);
		int ok = wld_set_target_buffer(r, screen);
		wld_fill_rectangle(r, colour, 0, 0, W, H);
		wld_copy_rectangle(r, window, 100, 50, 0, 0, 64, 64);
		wld_flush(r);
		usleep(50000);
		result(ok && seen(screen, 5, 5) == (colour & 0xffffff) && seen(screen, W - 1, H - 1) == (colour & 0xffffff), who, "its frame reaches the display's buffer");
		result(seen(screen, 110, 55) == 0xff0000 && seen(screen, 110, 105) == 0xff, who, "a window from before the change is drawn, right way up");
		// a small change later must leave the rest alone
		damage(screen, 10, 20, 30, 8);
		wld_set_target_buffer(r, screen);
		wld_fill_rectangle(r, 0xffffffff, 10, 20, 30, 8);
		wld_flush(r);
		usleep(50000);
		result(seen(screen, 10, 20) == 0xffffff && seen(screen, 39, 27) == 0xffffff && seen(screen, 10, 28) == (colour & 0xffffff) &&
		       seen(screen, 40, 20) == (colour & 0xffffff) && seen(screen, 110, 55) == 0xff0000, who, "a partial frame changes only its part");
		if (wld_is_gl(r)) result(!wld_gl_failed(r), who, "no drawing error");
		wld_destroy_renderer(r);
	}
	return failed;
}
