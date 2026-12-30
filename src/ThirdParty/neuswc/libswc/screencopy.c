// screencopy.c - pictures of a screen for screenshot tools and screen sharing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// wlr-screencopy-unstable-v1, which grim, OBS and xdg-desktop-portal-wlr speak. The picture is the frame that was last
// composited, read back, so it holds what windows drawn by the GPU show as well.

#include <wayland-server.h>
#include <wld/wld.h>

#include "screencopy.h"
#include "compositor.h"
#include "internal.h"
#include "output.h"
#include "pointer.h"
#include "screen.h"
#include "seat.h"
#include "shm.h"
#include "util.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "wlr-screencopy-unstable-v1-server-protocol.h"

struct frame {
	struct wl_resource *resource;
	struct screen *screen;
	struct wl_listener screen_destroy;
	struct wl_resource *buffer;
	struct wl_listener buffer_destroy;
	// inside the display, in its own pixels: a turned one lies on its side in the copy, its output says so
	int32_t x, y;
	uint32_t width, height;
	bool cursor, with_damage, waiting, used;
	// the GPU copies the pixels, taken over in parts so that nothing else waits
	struct wld_gl_reading *reading;
	struct wld_renderer *reader;
	pixman_box32_t damage;
	struct wl_list link;
};

static struct wl_list waiting = { &waiting, &waiting };
// rows at a time, a millisecond or less
#define ROWS 128
static struct wl_event_source *timer;

static void
unwait(struct frame *frame)
{
	if (!frame->waiting)
		return;
	frame->waiting = false;
#ifdef ENABLE_GPU
	if (frame->reading)
		wld_gl_end_reading(swc.backend->renderer, frame->reading);
	frame->reading = NULL;
#endif
	wl_list_remove(&frame->link);
	wl_list_remove(&frame->buffer_destroy.link);
	frame->buffer = NULL;
}

static void
fail(struct frame *frame)
{
	unwait(frame);
	zwlr_screencopy_frame_v1_send_failed(frame->resource);
}

// the pointer's picture over the pixels, its colours are premultiplied
static void
blend_cursor(struct frame *frame, uint8_t *pixels, size_t stride)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;
	uint32_t width, height, pitch;
	const uint8_t *map;
	int32_t left, top;

#ifdef ENABLE_DRM
	struct pointer_picture picture;

	if (!pointer || !pointer_on_display(pointer, frame->screen, &picture))
		return;
	map = (const uint8_t *)picture.pixels;
	width = picture.width, height = picture.height, pitch = width * 4;
	left = picture.x, top = picture.y;
#else
	struct wld_buffer *image = pointer && pointer->cursor.view.buffer ? pointer->cursor.buffer : NULL;
	left = pointer ? pointer->cursor.view.geometry.x - frame->screen->base.geometry.x : 0;
	top = pointer ? pointer->cursor.view.geometry.y - frame->screen->base.geometry.y : 0;
	if (!image || !wld_map(image))
		return;
	map = image->map;
	width = image->width, height = image->height, pitch = image->pitch;
#endif
	left -= frame->x;
	top -= frame->y;
	for (int32_t y = MAX(0, -top); y < (int32_t)height && top + y < (int32_t)frame->height; y++) {
		const uint32_t *from = (const uint32_t *)(map + (size_t)y * pitch);
		uint32_t *to = (uint32_t *)(pixels + (size_t)(top + y) * stride);

		for (int32_t x = MAX(0, -left); x < (int32_t)width && left + x < (int32_t)frame->width; x++) {
			uint32_t s = from[x], d = to[left + x], rest = 255 - (s >> 24), out = 0xff000000;

			for (int shift = 0; shift < 24; shift += 8) {
				uint32_t c = ((s >> shift) & 255) + (((d >> shift) & 255) * rest + 127) / 255;

				out |= (c > 255 ? 255 : c) << shift;
			}
			to[left + x] = out;
		}
	}
#ifndef ENABLE_DRM
	wld_unmap(image);
#endif
}

static bool
read_screen(struct frame *frame, uint8_t *pixels, size_t stride)
{
	struct wld_buffer *shown = compositor_get_buffer(frame->screen);

	if (!shown || shown->width < frame->x + frame->width || shown->height < frame->y + frame->height)
		return false;
#ifdef ENABLE_GPU
	if (wld_gl_read_target(swc.backend->renderer, shown, frame->x, frame->y, frame->width, frame->height, pixels, stride))
		return true;
#endif
	if (!wld_map(shown))
		return false;
	for (uint32_t y = 0; y < frame->height; y++)
		memcpy(pixels + y * stride, (const uint8_t *)shown->map + (frame->y + y) * (size_t)shown->pitch + (size_t)frame->x * 4,
		       (size_t)frame->width * 4);
	wld_unmap(shown);
	return true;
}

static void
send_ready(struct frame *frame, const struct swc_shm_buffer_info *info)
{
	const pixman_box32_t *box = &frame->damage;
	struct timespec now;

	if (frame->cursor)
		blend_cursor(frame, info->data, (size_t)info->stride);
	zwlr_screencopy_frame_v1_send_flags(frame->resource, 0);
	if (frame->with_damage)
		zwlr_screencopy_frame_v1_send_damage(frame->resource, box->x1, box->y1, MAX(box->x2 - box->x1, 0), MAX(box->y2 - box->y1, 0));
	clock_gettime(CLOCK_MONOTONIC, &now);
	unwait(frame);
	zwlr_screencopy_frame_v1_send_ready(frame->resource, (uint64_t)now.tv_sec >> 32, now.tv_sec & 0xffffffff, now.tv_nsec);
}

static void
finish_now(struct frame *frame)
{
	struct swc_shm_buffer_info info;

	if (!frame->screen || !shm_buffer_get_info(frame->buffer, &info) || !info.writable ||
	    !read_screen(frame, info.data, (size_t)info.stride)) {
		fail(frame);
		return;
	}
	send_ready(frame, &info);
}

#ifdef ENABLE_GPU
static int
continue_reading(void *data)
{
	struct frame *frame, *next;
	bool more = false;

	(void)data;
	wl_list_for_each_safe(frame, next, &waiting, link) {
		struct swc_shm_buffer_info info;
		int state = -1;

		if (!frame->reading)
			continue;
		if (!shm_buffer_get_info(frame->buffer, &info) || !info.writable) {
			fail(frame);
			continue;
		}
		if (frame->reader == swc.backend->renderer)
			state = wld_gl_continue_reading(frame->reading, info.data, (size_t)info.stride, ROWS);
		if (state == 0) {
			more = true;
			continue;
		}
		wld_gl_end_reading(swc.backend->renderer, frame->reading);
		frame->reading = NULL;
		if (state > 0)
			send_ready(frame, &info);
		else
			finish_now(frame);
	}
	if (more)
		wl_event_source_timer_update(timer, 1);
	return 0;
}
#endif

static void
finish(struct frame *frame, pixman_region32_t *damage)
{
	if (frame->reading)
		return;
	frame->damage = (pixman_box32_t){ 0, 0, (int32_t)frame->width, (int32_t)frame->height };
	if (damage) {
		const pixman_box32_t *e = pixman_region32_extents(damage);

		frame->damage.x1 = MAX(e->x1 - frame->x, 0);
		frame->damage.y1 = MAX(e->y1 - frame->y, 0);
		frame->damage.x2 = MIN(e->x2 - frame->x, frame->damage.x2);
		frame->damage.y2 = MIN(e->y2 - frame->y, frame->damage.y2);
	}
#ifdef ENABLE_GPU
	struct wld_buffer *shown = frame->screen ? compositor_get_buffer(frame->screen) : NULL;

	if (!timer)
		timer = wl_event_loop_add_timer(swc.event_loop, &continue_reading, NULL);
	if (timer && shown && shown->width >= frame->x + frame->width && shown->height >= frame->y + frame->height &&
	    (frame->reading = wld_gl_start_reading(swc.backend->renderer, shown, frame->x, frame->y, frame->width, frame->height))) {
		frame->reader = swc.backend->renderer;
		wl_event_source_timer_update(timer, 1);
		return;
	}
#endif
	finish_now(frame);
}

void
screencopy_repainted(struct screen *screen, pixman_region32_t *damage)
{
	struct frame *frame, *next;

	wl_list_for_each_safe(frame, next, &waiting, link) {
		pixman_box32_t box = { frame->x, frame->y, frame->x + (int32_t)frame->width, frame->y + (int32_t)frame->height };

		if (frame->screen == screen && pixman_region32_contains_rectangle(damage, &box) != PIXMAN_REGION_OUT)
			finish(frame, damage);
	}
}

void
screencopy_cursor_changed(void)
{
	struct frame *frame, *next;

	wl_list_for_each_safe(frame, next, &waiting, link)
		if (frame->cursor)
			finish(frame, NULL);
}

static void
handle_buffer_destroy(struct wl_listener *listener, void *data)
{
	struct frame *frame = wl_container_of(listener, frame, buffer_destroy);

	(void)data;
	fail(frame);
}

static void
start(struct frame *frame, struct wl_resource *buffer, bool with_damage)
{
	struct swc_shm_buffer_info info;

	if (frame->used) {
		wl_resource_post_error(frame->resource, ZWLR_SCREENCOPY_FRAME_V1_ERROR_ALREADY_USED, "this frame was copied already");
		return;
	}
	if (!shm_buffer_get_info(buffer, &info) || info.format != WL_SHM_FORMAT_XRGB8888 || info.width != (int32_t)frame->width ||
	    info.height != (int32_t)frame->height || info.stride < info.width * 4) {
		wl_resource_post_error(frame->resource, ZWLR_SCREENCOPY_FRAME_V1_ERROR_INVALID_BUFFER, "the buffer is not as announced");
		return;
	}
	frame->used = true;
	frame->with_damage = with_damage;
	frame->buffer = buffer;
	frame->buffer_destroy.notify = handle_buffer_destroy;
	wl_resource_add_destroy_listener(buffer, &frame->buffer_destroy);
	wl_list_insert(&waiting, &frame->link);
	frame->waiting = true;
	if (!with_damage)
		finish(frame, NULL);
}

static void
copy(struct wl_client *client, struct wl_resource *resource, struct wl_resource *buffer)
{
	struct frame *frame = wl_resource_get_user_data(resource);

	(void)client;
	if (frame)
		start(frame, buffer, false);
}

static void
copy_with_damage(struct wl_client *client, struct wl_resource *resource, struct wl_resource *buffer)
{
	struct frame *frame = wl_resource_get_user_data(resource);

	(void)client;
	if (frame)
		start(frame, buffer, true);
}

static const struct zwlr_screencopy_frame_v1_interface frame_impl = {
	.copy = copy,
	.destroy = destroy_resource,
	.copy_with_damage = copy_with_damage,
};

static void
handle_screen_destroy(struct wl_listener *listener, void *data)
{
	struct frame *frame = wl_container_of(listener, frame, screen_destroy);

	(void)data;
	wl_list_remove(&frame->screen_destroy.link);
	frame->screen = NULL;
	if (frame->waiting)
		fail(frame);
}

static void
frame_destroy(struct wl_resource *resource)
{
	struct frame *frame = wl_resource_get_user_data(resource);

	unwait(frame);
	if (frame->screen)
		wl_list_remove(&frame->screen_destroy.link);
	free(frame);
}

static void
new_frame(struct wl_client *client, struct wl_resource *manager, uint32_t id, int32_t cursor, struct wl_resource *output_resource,
          const struct swc_rectangle *region)
{
	struct output *output = wl_resource_get_user_data(output_resource);
	struct frame *frame = calloc(1, sizeof(*frame));
	uint32_t version = wl_resource_get_version(manager);

	if (!frame || !(frame->resource = wl_resource_create(client, &zwlr_screencopy_frame_v1_interface, version, id))) {
		free(frame);
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(frame->resource, &frame_impl, frame, &frame_destroy);
	frame->cursor = cursor;
	if (output && output->screen) {
		const struct mode *mode = &output->screen->planes.primary.mode;

		frame->width = mode->width;
		frame->height = mode->height;
		if (region) {
			pixman_box32_t box = { MAX(region->x, 0), MAX(region->y, 0), region->x + (int32_t)MIN(region->width, 1 << 20),
			                       region->y + (int32_t)MIN(region->height, 1 << 20) };
			int64_t x2, y2;

			screen_box_to_display(output->screen, &box);
			x2 = MIN(box.x2, mode->width);
			y2 = MIN(box.y2, mode->height);
			frame->x = MAX(box.x1, 0);
			frame->y = MAX(box.y1, 0);
			frame->width = x2 > frame->x ? (uint32_t)(x2 - frame->x) : 0;
			frame->height = y2 > frame->y ? (uint32_t)(y2 - frame->y) : 0;
		}
		frame->screen = output->screen;
		frame->screen_destroy.notify = handle_screen_destroy;
		wl_signal_add(&output->screen->destroy_signal, &frame->screen_destroy);
	}
	if (!frame->width || !frame->height) {
		frame->used = true;
		zwlr_screencopy_frame_v1_send_failed(frame->resource);
		return;
	}
	zwlr_screencopy_frame_v1_send_buffer(frame->resource, WL_SHM_FORMAT_XRGB8888, frame->width, frame->height, frame->width * 4);
	if (version >= ZWLR_SCREENCOPY_FRAME_V1_BUFFER_DONE_SINCE_VERSION)
		zwlr_screencopy_frame_v1_send_buffer_done(frame->resource);
}

static void
capture_output(struct wl_client *client, struct wl_resource *resource, uint32_t id, int32_t cursor, struct wl_resource *output)
{
	new_frame(client, resource, id, cursor, output, NULL);
}

static void
capture_output_region(struct wl_client *client, struct wl_resource *resource, uint32_t id, int32_t cursor, struct wl_resource *output,
                      int32_t x, int32_t y, int32_t width, int32_t height)
{
	struct swc_rectangle region = { .x = x, .y = y, .width = width > 0 ? (uint32_t)width : 0, .height = height > 0 ? (uint32_t)height : 0 };

	new_frame(client, resource, id, cursor, output, &region);
}

static const struct zwlr_screencopy_manager_v1_interface manager_impl = {
	.capture_output = capture_output,
	.capture_output_region = capture_output_region,
	.destroy = destroy_resource,
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &zwlr_screencopy_manager_v1_interface, version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

struct wl_global *
screencopy_create(struct wl_display *display)
{
	return wl_global_create(display, &zwlr_screencopy_manager_v1_interface, 3, NULL, &bind_manager);
}
