/* wld: dumb.c
 *
 * Copyright (c) 2013, 2014 Michael Forney
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "drm-private.h"
#include "drm.h"
#include "pixman.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>

#include <errno.h>
#include <string.h>
#ifdef WITH_GBM
#include <drm_fourcc.h>
#include <gbm.h>

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

struct dumb_context {
	struct wld_context base;
	int fd;
	enum wld_drm_scanout scanout;
	char *render_node;
	// itself and its buffers: the device stays open until the last of them is gone
	unsigned references;
#ifdef WITH_GBM
	struct gbm_device *gbm;
#endif
};

struct dumb_buffer {
	struct buffer base;
	struct wld_exporter exporter;
	struct dumb_context *context;
	uint32_t handle;
	void *scanout;
	bool shadowed;
#ifdef WITH_GBM
	struct gbm_bo *bo;
	uint64_t modifier;
	bool fetched;
#endif
};

#define BUFFER_IMPLEMENTS_FLUSH
#include "interface/buffer.h"
#include "interface/context.h"
#define DRM_DRIVER_NAME dumb
#include "interface/drm.h"
IMPL(dumb_context, wld_context)
IMPL(dumb_buffer, wld_buffer)

const struct wld_context_impl *dumb_context_impl = &wld_context_impl;

bool
driver_device_supported(uint32_t vendor_id, uint32_t device_id)
{
	return true;
}

struct wld_context *
driver_create_context(int drm_fd)
{
	struct dumb_context *context;

	if (!(context = malloc(sizeof *context)))
		return NULL;

	context_initialize(&context->base, &wld_context_impl);
	context->fd = drm_fd;
	context->scanout = WLD_DRM_SCANOUT_CPU;
	context->references = 1;
	context->render_node = NULL;
#ifdef WITH_GBM
	context->gbm = NULL;
#endif

	return &context->base;
}

struct wld_renderer *
context_create_renderer(struct wld_context *context)
{
	return wld_create_renderer(wld_pixman_context);
}

static bool export(struct wld_exporter *exporter, struct wld_buffer *base,
                   uint32_t type, union wld_object *object)
{
	struct dumb_buffer *buffer = dumb_buffer(base);

	switch (type) {
	case WLD_DRM_OBJECT_HANDLE:
		object->u32 = buffer->handle;
		return true;
	case WLD_DRM_OBJECT_PRIME_FD:
		if (drmPrimeHandleToFD(buffer->context->fd, buffer->handle,
		                       DRM_CLOEXEC, &object->i)
		    != 0) {
			return false;
		}

		return true;
#ifdef WITH_GBM
	case WLD_DRM_OBJECT_MODIFIER:
		if (!buffer->bo)
			return false;
		object->ptr = &buffer->modifier;
		return true;
	case WLD_DRM_OBJECT_FETCHED_BY:
		if (!buffer->bo || !buffer->fetched)
			return false;
		object->ptr = buffer->context->render_node;
		return true;
#endif
	case WLD_DRM_OBJECT_MEMORY:
		if (buffer->context->scanout != WLD_DRM_SCANOUT_FOREIGN || !buffer->shadowed)
			return false;
		object->ptr = buffer->scanout;
		return true;
	default:
		return false;
	}
}

static struct buffer *
new_buffer(struct dumb_context *context,
           uint32_t width, uint32_t height,
           uint32_t format, uint32_t handle,
           unsigned long pitch, bool shadowed)
{
	struct dumb_buffer *buffer;

	if (!(buffer = malloc(sizeof *buffer)))
		return NULL;

	buffer_initialize(&buffer->base, &wld_buffer_impl,
	                  width, height, format, pitch);
	buffer->context = context;
	context->references++;
	buffer->handle = handle;
	buffer->scanout = NULL;
	buffer->shadowed = shadowed;
#ifdef WITH_GBM
	buffer->bo = NULL;
#endif
	buffer->exporter.export = &export;
	wld_buffer_add_exporter(&buffer->base.base, &buffer->exporter);

	return &buffer->base;
}

EXPORT bool
wld_drm_set_scanout(struct wld_context *base, enum wld_drm_scanout kind)
{
	if (base->impl != dumb_context_impl)
		return false;
	struct dumb_context *context = dumb_context(base);

	if (kind != WLD_DRM_SCANOUT_CPU && kind != WLD_DRM_SCANOUT_FOREIGN) {
#ifdef WITH_GBM
		if (!context->gbm && !(context->gbm = gbm_create_device(context->fd)))
			return false;
		if (kind == WLD_DRM_SCANOUT_FETCHED && !context->render_node &&
		    !(context->render_node = drmGetRenderDeviceNameFromFd(context->fd)))
			return false;
#else
		return false;
#endif
	}
	context->scanout = kind;
	return true;
}

#ifdef WITH_GBM
static struct buffer *
create_gbm(struct dumb_context *context, uint32_t width, uint32_t height, uint32_t format)
{
	uint32_t flags = GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING;
	struct buffer *buffer;
	struct gbm_bo *bo;

	if (context->scanout == WLD_DRM_SCANOUT_LINEAR)
		flags |= GBM_BO_USE_LINEAR;
	bo = gbm_bo_create(context->gbm, width, height, format, flags);
	// what is made of it here has one plane at its start
	if (bo && (gbm_bo_get_plane_count(bo) != 1 || gbm_bo_get_offset(bo, 0) != 0)) {
		gbm_bo_destroy(bo);
		bo = gbm_bo_create(context->gbm, width, height, format, flags | GBM_BO_USE_LINEAR);
	}
	if (!bo)
		return NULL;
	if (!(buffer = new_buffer(context, width, height, format, gbm_bo_get_handle(bo).u32, gbm_bo_get_stride(bo), true))) {
		gbm_bo_destroy(bo);
		return NULL;
	}
	dumb_buffer(&buffer->base)->bo = bo;
	dumb_buffer(&buffer->base)->modifier = gbm_bo_get_modifier(bo);
	dumb_buffer(&buffer->base)->fetched = context->scanout == WLD_DRM_SCANOUT_FETCHED;
	return buffer;
}
#endif

struct buffer *
context_create_buffer(struct wld_context *base,
                      uint32_t width, uint32_t height,
                      uint32_t format, uint32_t flags)
{
	struct dumb_context *context = dumb_context(base);
	struct buffer *buffer;
	struct drm_mode_create_dumb create_dumb = {
		.height = height,
		.width = width,
		.bpp = format_bytes_per_pixel(format) * 8,
	};

#ifdef WITH_GBM
	if (flags & WLD_DRM_FLAG_SCANOUT && context->scanout != WLD_DRM_SCANOUT_CPU && context->scanout != WLD_DRM_SCANOUT_FOREIGN &&
	    (buffer = create_gbm(context, width, height, format)))
		return buffer;
#endif
	if (drmIoctl(context->fd, DRM_IOCTL_MODE_CREATE_DUMB, &create_dumb) != 0)
		goto error0;

	buffer = new_buffer(context, width, height, format,
	                    create_dumb.handle, create_dumb.pitch,
	                    flags & WLD_DRM_FLAG_SCANOUT);

	if (!buffer)
		goto error1;

	return buffer;

error1 : {
	struct drm_mode_destroy_dumb destroy_dumb = {
		.handle = create_dumb.handle
	};

	drmIoctl(context->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy_dumb);
}
error0:
	return NULL;
}

struct buffer *
context_import_buffer(struct wld_context *base,
                      uint32_t type, union wld_object object,
                      uint32_t width, uint32_t height,
                      uint32_t format, uint32_t pitch)
{
	struct dumb_context *context = dumb_context(base);
	uint32_t handle;

	switch (type) {
	case WLD_DRM_OBJECT_PRIME_FD:
		if (drmPrimeFDToHandle(context->fd, object.i, &handle) != 0)
			return NULL;
		break;
	default:
		return NULL;
	}

	return new_buffer(context, width, height, format, handle, pitch, false);
}

static void
release_context(struct dumb_context *context)
{
	if (--context->references > 0)
		return;
#ifdef WITH_GBM
	if (context->gbm)
		gbm_device_destroy(context->gbm);
#endif
	close(context->fd);
	free(context->render_node);
	free(context);
}

void
context_destroy(struct wld_context *base)
{
	release_context(dumb_context(base));
}

/**** Buffer ****/

bool
buffer_map(struct buffer *base)
{
	struct dumb_buffer *buffer = dumb_buffer(&base->base);
	struct drm_mode_map_dumb map_dumb = { .handle = buffer->handle };
	void *data;

#ifdef WITH_GBM
	// the CPU has a copy, each flush writes it through the driver, whatever the layout
	if (buffer->bo)
		return (buffer->base.base.map = calloc(buffer->base.base.height, buffer->base.base.pitch)) != NULL;
#endif
	if (drmIoctl(buffer->context->fd, DRM_IOCTL_MODE_MAP_DUMB,
	             &map_dumb)
	    != 0) {
		return false;
	}

	data = mmap(NULL, buffer->base.base.pitch * buffer->base.base.height,
	            PROT_READ | PROT_WRITE, MAP_SHARED,
	            buffer->context->fd, map_dumb.offset);

	if (data == MAP_FAILED)
		return false;

	buffer->scanout = data;
	if (buffer->shadowed) {
		buffer->base.base.map = calloc(buffer->base.base.height,
		                               buffer->base.base.pitch);
		if (!buffer->base.base.map) {
			munmap(data, buffer->base.base.pitch * buffer->base.base.height);
			buffer->scanout = NULL;
			return false;
		}
	} else {
		buffer->base.base.map = data;
	}

	return true;
}

void
buffer_flush(struct buffer *base)
{
	struct dumb_buffer *buffer = dumb_buffer(&base->base);
	pixman_box32_t *boxes;
	int count;

#ifdef WITH_GBM
	if (buffer->bo && base->base.map) {
		pixman_box32_t *e = pixman_region32_extents(&base->base.damage);
		int32_t x1 = MAX(e->x1, 0), y1 = MAX(e->y1, 0);
		int32_t x2 = MIN(e->x2, (int32_t)base->base.width), y2 = MIN(e->y2, (int32_t)base->base.height);
		uint32_t stride;
		void *data = NULL, *to;

		if (x2 <= x1 || y2 <= y1)
			return;
		to = gbm_bo_map(buffer->bo, x1, y1, x2 - x1, y2 - y1, GBM_BO_TRANSFER_WRITE, &stride, &data);
		if (!to)
			return;
		for (int32_t y = y1; y < y2; y++)
			memcpy((uint8_t *)to + (size_t)(y - y1) * stride,
			       (uint8_t *)base->base.map + (size_t)y * base->base.pitch + (size_t)x1 * 4, (size_t)(x2 - x1) * 4);
		gbm_bo_unmap(buffer->bo, data);
		return;
	}
#endif
	if (!buffer->shadowed || !buffer->scanout)
		return;

	boxes = pixman_region32_rectangles(&base->base.damage, &count);
	while (count--) {
		int32_t y;
		size_t offset = (size_t)boxes->y1 * base->base.pitch +
		                (size_t)boxes->x1 * 4;
		size_t size = (size_t)(boxes->x2 - boxes->x1) * 4;

		for (y = boxes->y1; y < boxes->y2; ++y) {
			memcpy((uint8_t *)buffer->scanout + offset,
			       (uint8_t *)base->base.map + offset, size);
			offset += base->base.pitch;
		}
		++boxes;
	}
}

bool
buffer_unmap(struct buffer *buffer)
{
	struct dumb_buffer *dumb = dumb_buffer(&buffer->base);

#ifdef WITH_GBM
	if (dumb->bo) {
		free(buffer->base.map);
		buffer->base.map = NULL;
		return true;
	}
#endif

	if (munmap(dumb->scanout,
	           buffer->base.pitch * buffer->base.height)
	    == -1) {
		return false;
	}

	if (dumb->shadowed)
		free(buffer->base.map);
	dumb->scanout = NULL;
	buffer->base.map = NULL;

	return true;
}

void
buffer_destroy(struct buffer *base)
{
	struct dumb_buffer *buffer = dumb_buffer(&base->base);
	struct drm_mode_destroy_dumb destroy_dumb = {
		.handle = buffer->handle
	};

#ifdef WITH_GBM
	if (buffer->bo) {
		gbm_bo_destroy(buffer->bo);
		release_context(buffer->context);
		free(buffer);
		return;
	}
#endif
	drmIoctl(buffer->context->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy_dumb);
	release_context(buffer->context);
	free(buffer);
}
