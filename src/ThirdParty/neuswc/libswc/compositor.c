/* swc: libswc/compositor.c
 *
 * Copyright (c) 2013-2020 Michael Forney
 *
 * Based in part upon compositor.c from weston, which is:
 *
 *     Copyright © 2010-2011 Intel Corporation
 *     Copyright © 2008-2011 Kristian Høgsberg
 *     Copyright © 2012 Collabora, Ltd.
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

#include "compositor.h"
#include "accessibility.h"
#ifndef ENABLE_DRM
#include "fb.h"
#endif
#include "pd_decoration.h"
#ifdef ENABLE_XWAYLAND
#include "xwm.h"
#endif

#ifdef __linux__
#include "../../../../linux/controlcenter/GlassBlur.h"
static uint32_t background_blur = GLASS_BLUR_DEFAULT;
#else
#define background_blur 30
#endif
#include "backend.h"
#include "data_device_manager.h"
#include "decor.h"
#ifdef ENABLE_DRM
#include "drm.h"
#endif
#include "event.h"
#include "keyboard.h"
#include "internal.h"
#include "screencopy.h"
#ifdef ENABLE_GPU
#include "gpu.h"
#endif
#include "launch.h"
#include "output.h"
#include "pointer.h"
#include "region.h"
#include "screen.h"
#include "session_lock.h"
#include "seat.h"
#include "shm.h"
#include "subsurface.h"
#include "surface.h"
#include "swc.h"
#include "util.h"
#include "plane.h"
#include "view.h"
#include "window.h"
#include "window_snap.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#if __has_include(<notify.h>)
#include <notify.h>
#else
// libSystem exports notify(3) but this sdk does not ship its header
#define NOTIFY_STATUS_OK 0
uint32_t notify_post(const char *name);
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_register_file_descriptor(const char *name, int *notify_fd, int flags, int *out_token);
uint32_t notify_set_state(int token, uint64_t state64);
uint32_t notify_get_state(int token, uint64_t *state64);
uint32_t notify_cancel(int token);
#endif
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef ENABLE_DRM
#include <wld/drm.h>
#endif
#include <wld/wld.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define DEFAULT_BG 0xff000000u

#define WINDOW_STYLE_SQUARE 0x1
#define WINDOW_STYLE_FLAT 0x2
// windows dragged to an edge of the screen stay as they are
#define WINDOW_STYLE_NO_SNAP 0x4
// games that ask to tear are shown at the display's refresh all the same
#define WINDOW_STYLE_NO_TEARING 0x8
static uint64_t window_style;

static uint32_t window_style_byte(int shift, uint32_t fallback);

static inline int32_t
clamp_i32(int64_t v)
{
	if (v > INT32_MAX) {
		return INT32_MAX;
	}
	if (v < INT32_MIN) {
		return INT32_MIN;
	}
	return (int32_t)v;
}

static inline uint32_t
span_u32(int32_t a, int32_t b)
{
	int64_t d = (int64_t)b - (int64_t)a;

	if (d <= 0) {
		return 0;
	}
	if (d > UINT32_MAX) {
		return UINT32_MAX;
	}
	return (uint32_t)d;
}

struct target {
	struct wld_surface *surface;
	// surface pixels to one unit of the screen's geometry: the screen's scale, or 1 when the renderer cannot scale
	float density;
	// the surface next_buffer and current_buffer came from, the screen's own or its finished one
	struct wld_surface *next_surface, *current_surface;
	struct wld_buffer *next_buffer, *current_buffer;
	// what the display shows when surface is not that already: magnified while zoomed, turned for a display that is
	// mounted turned
	struct wld_surface *zoom_surface;
	// it was shown last
	bool finished;
	// what changed in surface that zoom_surface does not show yet, in surface pixels
	pixman_region32_t zoom_damage;
	// the factor and offset it was last drawn with
	float zoom;
	int32_t zoom_x, zoom_y;
	struct swc_rectangle zoom_cursor;
	struct view *view;
	struct view_handler view_handler;
	uint32_t mask;
	// new buffers are wanted. The old ones go once a new one is shown, a display goes dark without the one it shows
	bool renew;
	struct wld_surface *retired;
	// the frame on its way to the display was made while the session was locked
	bool locked;
	// surface's display is on a card that fetches its frames, and what changed in surface that it was not sent yet
	bool fetched;
	struct screen *screen;
	pixman_region32_t unsent;

	struct wl_listener screen_destroy_listener;
};

static bool
handle_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t x,
              wl_fixed_t y);
static bool
handle_button(struct pointer_handler *handler, uint32_t time,
              struct button *button, uint32_t state);
static void
perform_update(void *data);

static struct pointer_handler pointer_handler = {
    .motion = handle_motion,
    .button = handle_button,
};

static struct {
	struct wl_list views;
	pixman_region32_t damage, opaque;
	struct wl_listener swc_listener;

	/* A mask of screens that have been repainted but are waiting on a page
	 * flip. */
	uint32_t pending_flips;

	/* A mask of screens that are scheduled to be repainted on the next idle. */
	uint32_t scheduled_updates;
	// that idle is on its way. A screen that waits for its flip stays scheduled, and must not hold up the others
	bool update_queued;

	bool updating;
	// the pointer's focus is looked up again on the next idle
	bool focus_scheduled;
	// compositor_damage_all() came during an update, whose end clears the damage and the schedule
	bool damage_all_after_update;
	struct wl_global *global;
	bool initialized;

	// how much the screen with the pointer is magnified, 1 is off
	float zoom;
} compositor;

static struct {
	bool active;
	int32_t x, y;
	uint32_t width, height;
	uint32_t color;
	uint32_t border_width;
} overlay;

struct swc_compositor swc_compositor = {
    .pointer_handler = &pointer_handler,
};

static void
handle_screen_destroy(struct wl_listener *listener, void *data)
{
	struct target *target =
	    wl_container_of(listener, target, screen_destroy_listener);

	if (target->zoom_surface)
		wld_destroy_surface(target->zoom_surface);
	pixman_region32_fini(&target->zoom_damage);
	pixman_region32_fini(&target->unsent);
	if (target->retired)
		wld_destroy_surface(target->retired);
	wld_destroy_surface(target->surface);
	free(target);
}

static struct target *
target_get(struct screen *screen)
{
	struct wl_listener *listener =
	    wl_signal_get(&screen->destroy_signal, &handle_screen_destroy);
	struct target *target;

	return listener ? wl_container_of(listener, target, screen_destroy_listener)
	                : NULL;
}

static void
handle_screen_frame(struct view_handler *handler, uint32_t time)
{
	struct target *target = wl_container_of(handler, target, view_handler);
	struct compositor_view *view;

	compositor.pending_flips &= ~target->mask;
	if (target->locked)
		session_lock_presented(target->mask);

	wl_list_for_each(view, &compositor.views, link)
	{
		if (view->visible && view->base.screens & target->mask) {
			view_frame(&view->base, time);
		}
	}

	if (target->current_buffer) {
		wld_surface_release(target->current_surface, target->current_buffer);
	}

	target->current_buffer = target->next_buffer;
	target->current_surface = target->next_surface;
	if (target->retired && target->current_surface != target->retired) {
		wld_destroy_surface(target->retired);
		target->retired = NULL;
	}

#ifdef ENABLE_DRM
	// the card has stopped fetching its frames: what it shows may be old, and the CPU brings the next ones
	if (target->fetched && !target->renew && !drm_still_fetches(target->screen->card)) {
		target->renew = true;
		compositor_damage_all();
	}
#endif

	// not wanted any more and nothing on screen comes from it any more
	if (target->zoom_surface && !target->finished && target->current_surface != target->zoom_surface) {
		wld_destroy_surface(target->zoom_surface);
		target->zoom_surface = NULL;
	}

	/* If we had scheduled updates that couldn't run because we were waiting on
	 * a page flip, run them now. If the compositor is currently updating, then
	 * the frame finished immediately, and we can be sure that there are no
	 * pending updates. */
	if (compositor.scheduled_updates && !compositor.updating) {
		perform_update(NULL);
	}
}

static const struct view_handler_impl screen_view_handler = {
    .frame = handle_screen_frame,
};

static int
target_swap_buffers(struct target *target, struct wld_surface *surface)
{
	target->next_buffer = wld_surface_take(surface);
	target->next_surface = surface;
	return view_attach(target->view, target->next_buffer);
}

static struct wld_surface *
screen_surface(struct screen *screen, uint32_t width, uint32_t height)
{
#ifdef ENABLE_DRM
	struct wld_context *context = screen->card->context;
#else
	struct wld_context *context = swc.backend->context;
	(void)screen;
#endif
	return wld_create_surface(context, width, height, WLD_FORMAT_XRGB8888,
#ifdef ENABLE_DRM
	                          WLD_DRM_FLAG_SCANOUT
#else
	                          WLD_FLAG_MAP
#endif
	);
}

// the surface everything is drawn on: the display's pixels, upright
static struct wld_surface *
composite_surface(struct target *target, struct screen *screen)
{
	uint32_t width, height;

#ifdef ENABLE_DRM
	target->fetched = drm_choose_way(screen->card);
#endif
	target->density = wld_set_density(swc.backend->renderer, screen->scale) ? screen->scale : 1;
	wld_set_density(swc.backend->renderer, 1);
	screen_pixels(screen, &width, &height);
	if (target->density != screen->scale)
		return screen_surface(screen, screen->base.geometry.width, screen->base.geometry.height);
	return screen_surface(screen, width, height);
}

static struct target *
target_new(struct screen *screen)
{
	struct target *target;

	if (!(target = calloc(1, sizeof(*target)))) {
		goto error0;
	}

	target->screen = screen;
	target->zoom = 1;
	pixman_region32_init(&target->zoom_damage);
	pixman_region32_init(&target->unsent);
	if (!(target->surface = composite_surface(target, screen))) {
		goto error1;
	}

	target->view = &screen->planes.primary.view;
	target->view_handler.impl = &screen_view_handler;
	wl_list_insert(&target->view->handlers, &target->view_handler.link);
	target->current_buffer = NULL;
	target->mask = screen_mask(screen);

	target->screen_destroy_listener.notify = &handle_screen_destroy;
	wl_signal_add(&screen->destroy_signal, &target->screen_destroy_listener);

	return target;

error1:
	free(target);
error0:
	return NULL;
}

static void
schedule_updates(uint32_t screens);

void
compositor_renew_buffers(void)
{
	struct compositor_view *view;
	struct screen *screen;

	// another renderer, which was told of nothing yet
	wl_list_for_each(view, &compositor.views, link)
		view->told = NULL;

	wl_list_for_each(screen, &swc.screens, link) {
		struct target *target = target_get(screen);

		if (target)
			target->renew = true;
	}
}

// true when the whole screen is to be drawn
static bool
renew_buffers(struct target *target, struct screen *screen)
{
	struct wld_surface *surface;

	if (!target->renew || target->retired || compositor.pending_flips & target->mask || !(surface = composite_surface(target, screen)))
		return false;
	target->renew = false;
	if (target->current_surface == target->surface)
		target->retired = target->surface;
	else
		wld_destroy_surface(target->surface);
	target->surface = surface;
	if (target->zoom_surface && target->current_surface != target->zoom_surface) {
		wld_destroy_surface(target->zoom_surface);
		target->zoom_surface = NULL;
	}
	return true;
}

// the target's buffers belong to the old size, a fresh surface replaces them and the whole screen repaints
void
compositor_screen_resized(struct screen *screen)
{
	struct target *target = target_get(screen);
	struct swc_rectangle *geom = &screen->base.geometry;
	struct wld_surface *surface;

	if (!target)
		return;
	surface = composite_surface(target, screen);
	if (!surface)
		return;
	if (target->current_buffer)
		wld_surface_release(target->current_surface, target->current_buffer);
	if (target->zoom_surface)
		wld_destroy_surface(target->zoom_surface);
	target->zoom_surface = NULL;
	target->finished = false;
	if (target->retired)
		wld_destroy_surface(target->retired);
	target->retired = NULL;
	target->renew = false;
	wld_destroy_surface(target->surface);
	target->surface = surface;
	target->current_buffer = NULL;
	target->next_buffer = NULL;
	compositor.pending_flips &= ~target->mask;
	pixman_region32_union_rect(&compositor.damage, &compositor.damage, geom->x, geom->y, geom->width, geom->height);
	schedule_updates(target->mask);
}

// the same buffers' worth of display, laid out anew: what it shows stays until the first frame of the new layout
void
compositor_screen_rescaled(struct screen *screen)
{
	struct target *target = target_get(screen);

	if (target)
		target->renew = true;
	compositor_damage_all();
}

#ifdef ENABLE_DRM
bool
compositor_flip_pending(struct screen *screen)
{
	return compositor.pending_flips & screen_mask(screen) || __atomic_load_n(&screen->planes.primary.busy, __ATOMIC_RELAXED);
}

void
compositor_finish_reading(struct wld_buffer *buffer)
{
#ifdef ENABLE_GPU
	struct screen *screen;

	wld_gl_finish_content(swc.backend->renderer, buffer);
	wl_list_for_each(screen, &swc.screens, link) {
		if (__atomic_load_n(&screen->planes.primary.waiting_fence, __ATOMIC_RELAXED) >= 0) {
			wld_gl_finish_reading(swc.backend->renderer, buffer);
			return;
		}
	}
#endif
}

void
compositor_screen_added(struct screen *screen)
{
	struct swc_rectangle *geom = &screen->base.geometry;

	target_new(screen);
	compositor_update_screens();
	pixman_region32_union_rect(&compositor.damage, &compositor.damage, geom->x, geom->y, geom->width, geom->height);
	schedule_updates(screen_mask(screen));
}

static bool
centred_in(const struct compositor_view *view, const struct swc_rectangle *area)
{
	const struct swc_rectangle *geom = &view->base.geometry;

	return rectangle_contains_point(area, geom->x + (int32_t)geom->width / 2, geom->y + (int32_t)geom->height / 2);
}

void
compositor_screen_removed(struct screen *screen, const struct swc_rectangle *was, struct screen *heir)
{
	struct swc_rectangle *usable = &heir->base.usable_geometry;
	struct compositor_view *view;

	compositor.pending_flips &= ~screen_mask(screen);
	compositor.scheduled_updates &= ~screen_mask(screen);
	wl_list_for_each(view, &compositor.views, link)
	{
		struct swc_rectangle *geom = &view->base.geometry;
		int32_t x, y;

		if (!view->window || !centred_in(view, was))
			continue;
		// at the same place of the other display, all of it to be seen where it fits
		x = usable->x + geom->x - was->x;
		y = usable->y + geom->y - was->y;
		x = MAX(usable->x, MIN(x, usable->x + (int32_t)usable->width - (int32_t)geom->width));
		y = MAX(usable->y, MIN(y, usable->y + (int32_t)usable->height - (int32_t)geom->height));
		swc_window_set_position(&view->window->base, x, y);
	}
}

void
compositor_screens_moved(const struct swc_rectangle *was)
{
	struct compositor_view *view;
	struct screen *screen;

	if (!compositor.initialized)
		return;
	wl_list_for_each(view, &compositor.views, link)
	{
		const struct swc_rectangle *geom = &view->base.geometry;

		if (!view->window)
			continue;
		wl_list_for_each(screen, &swc.screens, link)
		{
			const struct swc_rectangle *from = &was[screen->id], *to = &screen->base.geometry;
			const struct swc_rectangle *usable = &screen->base.usable_geometry;
			int32_t x = geom->x - from->x + to->x, y = geom->y - from->y + to->y;

			if (!centred_in(view, from))
				continue;
			// a smaller display still shows all of it, where it fits
			if ((from->width != to->width || from->height != to->height) && geom->width < from->width) {
				x = MAX(usable->x, MIN(x, usable->x + (int32_t)usable->width - (int32_t)geom->width));
				y = MAX(usable->y, MIN(y, usable->y + (int32_t)usable->height - (int32_t)geom->height));
			}
			if (x != geom->x || y != geom->y)
				swc_window_set_position(&view->window->base, x, y);
			break;
		}
	}
}

void
compositor_update_screens(void)
{
	struct compositor_view *view;

	wl_list_for_each(view, &compositor.views, link)
		view_update_screens(&view->base);
}
#endif

/* Rendering {{{ */

static void
clip_to_subsurface_parent(struct compositor_view *view, pixman_region32_t *region)
{
	struct subsurface *sub = view->surface ? view->surface->subsurface : NULL;

	while (sub && sub->parent && sub->parent->view) {
		struct compositor_view *parent = compositor_view(sub->parent->view);
		const struct swc_rectangle *pg = &parent->base.geometry;
		pixman_region32_t parent_rect;

		pixman_region32_init_rect(&parent_rect, pg->x, pg->y, pg->width, pg->height);
		pixman_region32_intersect(region, region, &parent_rect);
		pixman_region32_fini(&parent_rect);
		sub = sub->parent->subsurface;
	}
}

// a region in the pixels of something with sx, sy of them to a unit and unit 0, 0 at x, y. The edges are rounded as the
// renderer rounds them, or out to the next whole pixel and grow more
static void
region_to_pixels(pixman_region32_t *out, pixman_region32_t *in, const struct wld_source *s, int grow)
{
	int count;
	pixman_box32_t *b = pixman_region32_rectangles(in, &count);
	pixman_region32_t pixels;

	pixman_region32_init(&pixels);
	for (int i = 0; i < count; i++) {
		int32_t x1 = (int32_t)floorf(s->x + b[i].x1 * s->sx + (grow < 0 ? 0.5f : 0)) - MAX(grow, 0);
		int32_t y1 = (int32_t)floorf(s->y + b[i].y1 * s->sy + (grow < 0 ? 0.5f : 0)) - MAX(grow, 0);
		int32_t x2 = (int32_t)(grow < 0 ? floorf(s->x + b[i].x2 * s->sx + 0.5f) : ceilf(s->x + b[i].x2 * s->sx) + grow);
		int32_t y2 = (int32_t)(grow < 0 ? floorf(s->y + b[i].y2 * s->sy + 0.5f) : ceilf(s->y + b[i].y2 * s->sy) + grow);

		if (x2 > x1 && y2 > y1)
			pixman_region32_union_rect(&pixels, &pixels, x1, y1, (uint32_t)(x2 - x1), (uint32_t)(y2 - y1));
	}
	pixman_region32_copy(out, &pixels);
	pixman_region32_fini(&pixels);
}

// the units that have any of the pixels
static void
region_to_units(pixman_region32_t *out, pixman_region32_t *in, float density)
{
	region_to_pixels(out, in, &(struct wld_source){ 0, 0, 1 / density, 1 / density }, 0);
}

static bool
plain_source(const struct wld_source *s)
{
	return s->x == 0 && s->y == 0 && s->sx == 1 && s->sy == 1;
}

/* check the client's window buffer is opaque */
static bool
view_buffer_is_opaque(struct compositor_view *view)
{
	const struct swc_rectangle *geom = &view->base.geometry;
	struct wld_buffer *buffer = view->base.buffer;
	uint32_t x1, y1, width, height;

	if (view->buffer_opaque_valid) {
		return view->buffer_opaque;
	}

	view->buffer_opaque_valid = true;
	view->buffer_opaque = false;
	if (!buffer || !wld_format_has_alpha(buffer->format)) {
		return false;
	}

	if (view->window) {
		if (view->buffer_offset_x < 0 || view->buffer_offset_y < 0) {
			return false;
		}
		x1 = (uint32_t)view->buffer_offset_x;
		y1 = (uint32_t)view->buffer_offset_y;
		width = geom->width;
		height = geom->height;
	} else {
		x1 = 0;
		y1 = 0;
		width = buffer->width;
		height = buffer->height;
	}

	if (!plain_source(&view->source)) {
		const struct wld_source *s = &view->source;

		// a pixel more or less at the edges does not matter, the whole buffer is what is asked about mostly
		if (view->window) {
			width = (uint32_t)(width * s->sx), height = (uint32_t)(height * s->sy);
			x1 = (uint32_t)(s->x + x1 * s->sx), y1 = (uint32_t)(s->y + y1 * s->sy);
		}
	}
	if (x1 > buffer->width || y1 > buffer->height ||
	    width > buffer->width - x1 || height > buffer->height - y1 ||
	    !wld_map(buffer)) {
		return false;
	}

	// a large window has millions of pixels, so only those are looked at that changed
	pixman_box32_t asked = { (int32_t)x1, (int32_t)y1, (int32_t)(x1 + width), (int32_t)(y1 + height) }, *b;
	int count;

	if (view->has_clear && (int32_t)view->clear_x >= asked.x1 && (int32_t)view->clear_x < asked.x2 &&
	    (int32_t)view->clear_y >= asked.y1 && (int32_t)view->clear_y < asked.y2 &&
	    ((const uint8_t *)buffer->map)[(size_t)view->clear_y * buffer->pitch + (size_t)view->clear_x * 4 + 3] != 0xff) {
		wld_unmap(buffer);
		return false;
	}
	view->has_clear = false;
	view->buffer_opaque = true;
	pixman_region32_t unknown;
	pixman_region32_init(&unknown);
	pixman_region32_intersect_rect(&unknown, &view->opaque_unknown, asked.x1, asked.y1, width, height);
	b = pixman_region32_rectangles(&unknown, &count);
	for (int i = 0; i < count && view->buffer_opaque; i++) {
		for (int32_t y = b[i].y1; y < b[i].y2 && view->buffer_opaque; ++y) {
			const uint8_t *row = (const uint8_t *)buffer->map + (size_t)y * buffer->pitch;

			for (int32_t x = b[i].x1; x < b[i].x2; ++x) {
				if (row[(size_t)x * 4 + 3] != 0xff) {
					view->buffer_opaque = false;
					view->has_clear = true;
					view->clear_x = (uint32_t)x, view->clear_y = (uint32_t)y;
					break;
				}
			}
		}
	}
	if (view->buffer_opaque)
		pixman_region32_subtract(&view->opaque_unknown, &view->opaque_unknown, &unknown);
	pixman_region32_fini(&unknown);
	wld_unmap(buffer);

	return view->buffer_opaque;
}

// the four corner squares a rounded window does not fully cover, in global coordinates
static void
corner_region(struct compositor_view *view, pixman_region32_t *corners)
{
	const struct swc_rectangle *g = &view->base.geometry;
	int32_t r = view->corner_radius;

	pixman_region32_init(corners);
	if (r == 0 || g->width < 2 * (uint32_t)r || g->height < 2 * (uint32_t)r)
		return;
	// a title strip above the content brings its own rounded top corners
	if (!view->decor.top) {
		pixman_region32_union_rect(corners, corners, g->x, g->y, r, r);
		pixman_region32_union_rect(corners, corners, g->x + g->width - r, g->y, r, r);
	}
	pixman_region32_union_rect(corners, corners, g->x, g->y + g->height - r, r, r);
	pixman_region32_union_rect(corners, corners, g->x + g->width - r, g->y + g->height - r, r, r);
}

// the window a view belongs to, itself unless it is a subsurface
static struct compositor_view *
stack_root(struct compositor_view *view)
{
	struct surface *surface = view->surface;
	struct compositor_view *root;

	while (surface && surface->subsurface && surface->subsurface->parent)
		surface = surface->subsurface->parent;
	root = surface && surface->view ? compositor_view(surface->view) : NULL;
	return root ? root : view;
}

// a view that is a pane of glass with corners of its own, as set_blur_radius says, and where it is
static bool
glass_pane(struct compositor_view *view, pixman_box32_t *pane)
{
	const struct swc_rectangle *geom = &view->base.geometry;
	const pixman_box32_t *blur;

	if (!view->surface || !view->surface->state.blur_radius || !pixman_region32_not_empty(&view->surface->state.blur))
		return false;
	blur = pixman_region32_extents(&view->surface->state.blur);
	pane->x1 = blur->x1 + geom->x - view->buffer_offset_x;
	pane->y1 = blur->y1 + geom->y - view->buffer_offset_y;
	pane->x2 = blur->x2 + geom->x - view->buffer_offset_x;
	pane->y2 = blur->y2 + geom->y - view->buffer_offset_y;
	return true;
}

// how much of a view shows, 1 is all of it
static float
opacity(struct compositor_view *view)
{
	return view->surface ? 1 - (float)view->surface->state.faded / (float)UINT32_MAX : 1;
}

// blurs what is already composited under a translucent view, where it asks for that
static void
repaint_blur(struct target *target, struct compositor_view *view, pixman_region32_t *damage)
{
	const struct swc_rectangle *geom = &view->base.geometry, *target_geom = &target->view->geometry;
	pixman_region32_t blur, visible;
	pixman_box32_t pane;

	if (!background_blur || !view->base.buffer || opacity(view) <= 0 || !pixman_region32_not_empty(&view->surface->state.blur) ||
	    accessibility_has(ACCESSIBILITY_REDUCE_TRANSPARENCY))
		return;
	pixman_region32_init(&blur);
	pixman_region32_init_with_extents(&visible, &view->extents);
	pixman_region32_intersect(&visible, &visible, damage);
	pixman_region32_subtract(&visible, &visible, &view->clip);
	pixman_region32_copy(&blur, &view->surface->state.blur);
	pixman_region32_translate(&blur, geom->x - view->buffer_offset_x, geom->y - view->buffer_offset_y);
	pixman_region32_intersect(&blur, &blur, &visible);
	pixman_region32_translate(&blur, -target_geom->x, -target_geom->y);
	wld_set_opacity(swc.backend->renderer, opacity(view));
	if (glass_pane(view, &pane))
		wld_blur_region_rounded(swc.backend->renderer, &blur, background_blur, pane.x1 - target_geom->x, pane.y1 - target_geom->y,
		                        (uint32_t)(pane.x2 - pane.x1), (uint32_t)(pane.y2 - pane.y1), view->surface->state.blur_radius);
	else
		wld_blur_region(swc.backend->renderer, &blur, background_blur);
	wld_set_opacity(swc.backend->renderer, 1);
	pixman_region32_fini(&visible);
	pixman_region32_fini(&blur);
}

// a window's shadow, drawn before the lowest surface of the window so it never lands on its content
static void
repaint_shadow(struct target *target, struct compositor_view *view, pixman_region32_t *damage)
{
	const struct swc_rectangle *geom = &view->base.geometry, *target_geom = &target->view->geometry;
	pixman_region32_t shadow, interior;
	int32_t win_y = geom->y - (int32_t)view->decor.top;
	uint32_t win_h = geom->height + view->decor.top;
	uint32_t r = view->corner_radius, square = r;
	pixman_box32_t pane;
	// glass that fills its window: the shadow has its corners and stays out from under it
	bool glass = glass_pane(view, &pane) && !view->decor.top && pane.x1 == geom->x && pane.y1 == geom->y &&
	    pane.x2 == geom->x + (int32_t)geom->width && pane.y2 == geom->y + (int32_t)geom->height;

	// a tiny or off-screen helper window gets none, its shadow would only smudge the edge of the screen
	if (!view->base.buffer || !view->shadow || opacity(view) <= 0 || geom->width < 32 || geom->height < 32 ||
	    geom->y + (int32_t)geom->height <= target_geom->y)
		return;

	pixman_region32_init_with_extents(&shadow, &view->extents);
	pixman_region32_intersect(&shadow, &shadow, damage);
	pixman_region32_subtract(&shadow, &shadow, &view->clip);
	// the interior is left out so a translucent window is not darkened, only the
	// 4 corner squares stay in, a rounded window shows the shadow there
	// a program that draws its own, rounder corners says so with an opaque region that leaves them out
	if (r && !view->decor.top && wld_format_has_alpha(view->base.buffer->format) &&
	    pixman_region32_not_empty(&view->surface->state.opaque))
		square = MAX(r, 24);
	if (glass)
		r = square = MIN(view->surface->state.blur_radius, MIN(geom->width, geom->height) / 2);
	pixman_region32_init(&interior);
	if (r == 0) {
		pixman_region32_union_rect(&interior, &interior, geom->x, win_y, geom->width, win_h);
	} else {
		if (geom->width > 2 * square)
			pixman_region32_union_rect(&interior, &interior, geom->x + (int32_t)square, win_y,
			                           geom->width - 2 * square, win_h);
		if (win_h > 2 * square)
			pixman_region32_union_rect(&interior, &interior, geom->x, win_y + (int32_t)square,
			                           geom->width, win_h - 2 * square);
	}
	pixman_region32_subtract(&shadow, &shadow, &interior);
	pixman_region32_fini(&interior);
	if (pixman_region32_not_empty(&shadow)) {
		pixman_region32_translate(&shadow, -target_geom->x, -target_geom->y);
		wld_set_opacity(swc.backend->renderer, opacity(view));
		// the shadow falls under the title strip and the content as one window
		(glass ? wld_draw_shadow_around : wld_draw_shadow)(swc.backend->renderer, &shadow, geom->x - target_geom->x,
		                win_y - target_geom->y, geom->width, win_h, r,
		                window_style_byte(8, WINDOW_SHADOW_BLUR),
		                window_style_byte(16, WINDOW_SHADOW_OFFSET),
		                window_style_byte(24, WINDOW_SHADOW_ALPHA));
		wld_set_opacity(swc.backend->renderer, 1);
	}
	pixman_region32_fini(&shadow);
}

static void
repaint_view(struct target *target, struct compositor_view *view,
             pixman_region32_t *damage)
{
	struct compositor_view *root = stack_root(view);
	pixman_region32_t geom_region, buffer_region, border_region, view_damage,
	    buffer_damage, border_damage;
	const struct swc_rectangle *geom = &view->base.geometry,
	                           *target_geom = &target->view->geometry;
	int32_t buf_x, buf_y;
	uint32_t buf_w, buf_h;
	int64_t total_border;

	if (!view->base.buffer || opacity(view) <= 0) {
		return;
	}

	buf_w = view->content_width;
	buf_h = view->content_height;
	buf_x = geom->x - view->buffer_offset_x;
	buf_y = geom->y - view->buffer_offset_y;

	total_border =
	    (int64_t)view->border.outwidth + (int64_t)view->border.inwidth;
	pixman_region32_init_rect(&geom_region, geom->x, geom->y, geom->width,
	                          geom->height);
	if (view->window) {
		pixman_region32_init_rect(&buffer_region, geom->x, geom->y, geom->width,
		                          geom->height);
	} else {
		pixman_region32_init_rect(&buffer_region, buf_x, buf_y, buf_w, buf_h);
	}
	clip_to_subsurface_parent(view, &buffer_region);
	pixman_region32_init_rect(&border_region,
	                          geom->x - (int32_t)total_border,
	                          geom->y - (int32_t)total_border,
	                          geom->width + (uint32_t)(2 * total_border),
	                          geom->height + (uint32_t)(2 * total_border));
	pixman_region32_subtract(&border_region, &border_region, &geom_region);
	pixman_region32_init_with_extents(&view_damage, &view->extents);
	pixman_region32_init(&buffer_damage);
	pixman_region32_init(&border_damage);

	pixman_region32_intersect(&view_damage, &view_damage, damage);
	pixman_region32_subtract(&view_damage, &view_damage, &view->clip);
	pixman_region32_intersect(&border_damage, &view_damage, &border_region);
	pixman_region32_intersect(&buffer_damage, &view_damage, &buffer_region);

	// a pane of glass was blurred before its shadow was drawn, so the shadow does not get into it
	if (root != view || !glass_pane(view, &(pixman_box32_t){ 0 }))
		repaint_blur(target, view, damage);

	wld_set_source(swc.backend->renderer, &view->source);
	wld_set_opacity(swc.backend->renderer, opacity(view));
	// a rounded window's corners blend through its shape, also where a subsurface reaches them
	if (root->corner_radius && pixman_region32_not_empty(&buffer_damage)) {
		pixman_region32_t corners;

		corner_region(root, &corners);
		pixman_region32_intersect(&corners, &corners, &buffer_damage);
		pixman_region32_subtract(&buffer_damage, &buffer_damage, &corners);
		if (pixman_region32_not_empty(&corners)) {
			pixman_region32_translate(&corners, -buf_x, -buf_y);
			wld_blend_region_rounded(swc.backend->renderer, view->buffer, buf_x - target_geom->x,
			                         buf_y - target_geom->y, &corners,
			                         root->base.geometry.x - target_geom->x,
			                         root->base.geometry.y - target_geom->y,
			                         root->base.geometry.width, root->base.geometry.height,
			                         root->corner_radius);
		}
		pixman_region32_fini(&corners);
	}

	if (pixman_region32_not_empty(&buffer_damage)) {
		pixman_region32_translate(&buffer_damage,
		                          -geom->x + view->buffer_offset_x,
		                          -geom->y + view->buffer_offset_y);
		if (view->surface && view->surface->state.faded) {
			wld_blend_region(swc.backend->renderer, view->buffer,
			                 buf_x - target_geom->x, buf_y - target_geom->y,
			                 &buffer_damage);
		} else if (wld_format_has_alpha(view->buffer->format)) {
			pixman_region32_t opaque_damage, blend_damage;

			/* keep pixels that we know are opaque on the accelerated path; only
			 * pixels which might have alpha need blending. */
			pixman_region32_init(&opaque_damage);
			pixman_region32_intersect(&opaque_damage, &buffer_damage,
			                          &view->surface->state.opaque);
			pixman_region32_init(&blend_damage);
			pixman_region32_subtract(&blend_damage, &buffer_damage,
			                         &opaque_damage);

			if (!pixman_region32_not_empty(&blend_damage) ||
			    view_buffer_is_opaque(view)) {
				wld_copy_region(swc.backend->renderer, view->buffer,
				                buf_x - target_geom->x,
				                buf_y - target_geom->y, &buffer_damage);
			} else {
				wld_copy_region(swc.backend->renderer, view->buffer,
				                buf_x - target_geom->x,
				                buf_y - target_geom->y, &opaque_damage);
				wld_blend_region(swc.backend->renderer, view->buffer,
				                 buf_x - target_geom->x,
				                 buf_y - target_geom->y, &blend_damage);
			}

			pixman_region32_fini(&blend_damage);
			pixman_region32_fini(&opaque_damage);
		} else {
			wld_copy_region(swc.backend->renderer, view->buffer,
			                buf_x - target_geom->x, buf_y - target_geom->y,
			                &buffer_damage);
		}
	}

	wld_set_source(swc.backend->renderer, NULL);
	wld_set_opacity(swc.backend->renderer, 1);
	pixman_region32_fini(&view_damage);
	pixman_region32_fini(&buffer_damage);

	pixman_region32_t in_rect;
	pixman_region32_init_rect(&in_rect,
	                          geom->x - view->border.inwidth,
	                          geom->y - view->border.inwidth,
	                          geom->width + (2 * view->border.inwidth),
	                          geom->height + (2 * view->border.inwidth));

	pixman_region32_t out_border;
	pixman_region32_init(&out_border);
	pixman_region32_subtract(&out_border, &border_damage, &in_rect);

	pixman_region32_t in_border;
	pixman_region32_init(&in_border);
	pixman_region32_subtract(&in_border, &in_rect, &geom_region);
	pixman_region32_intersect(&in_border, &in_border, &border_damage);

	pixman_region32_fini(&geom_region);
	pixman_region32_fini(&buffer_region);
	pixman_region32_fini(&border_region);

	/* Draw border */
	if (view->border.outwidth > 0 && pixman_region32_not_empty(&out_border)) {
		pixman_region32_translate(&out_border, -target_geom->x,
		                          -target_geom->y);
		wld_fill_region(swc.backend->renderer, view->border.outcolor, &out_border);
	}

	if (view->border.inwidth > 0 && pixman_region32_not_empty(&in_border)) {
		pixman_region32_translate(&in_border, -target_geom->x, -target_geom->y);
		wld_fill_region(swc.backend->renderer, view->border.incolor, &in_border);
	}

	pixman_region32_fini(&border_damage);
	pixman_region32_fini(&in_rect);
	pixman_region32_fini(&out_border);
	pixman_region32_fini(&in_border);

	if ((view->decor.top || view->decor.right || view->decor.bottom ||
	     view->decor.left)) {
		decor_repaint(swc.backend->renderer, target_geom, view, damage);
	}
}

// where a dragged window would go. It grows out of the window and fades, from and to are the two ends of that
#define PREVIEW_MS 180
#define PREVIEW_STEP 8

static struct {
	struct compositor_view *view;
	struct swc_rectangle from, to, now;
	float alpha_from, alpha_to, alpha;
	uint32_t start;
	bool drawn;
	struct wl_event_source *timer;
} preview;

static uint32_t
premultiplied(float alpha, uint32_t level)
{
	uint32_t a = (uint32_t)(alpha * 255 + 0.5f), c = (uint32_t)(alpha * level + 0.5f);

	return a << 24 | c << 16 | c << 8 | c;
}

static void
draw_preview(struct target *target, pixman_region32_t *damage)
{
	const struct swc_rectangle *r = &preview.now, *target_geom = &target->view->geometry;
	int32_t x = r->x - target_geom->x, y = r->y - target_geom->y;
	uint32_t radius = window_style & WINDOW_STYLE_SQUARE ? 0 : WINDOW_CORNER_RADIUS;
	pixman_region32_t region;

	preview.drawn = true;
	if (preview.alpha <= 0 || r->width < 8 || r->height < 8)
		return;
	pixman_region32_init_rect(&region, r->x, r->y, r->width, r->height);
	pixman_region32_intersect(&region, &region, damage);
	pixman_region32_translate(&region, -target_geom->x, -target_geom->y);
	// the darker rim is what shows over a white window
	wld_fill_rounded(swc.backend->renderer, premultiplied(0.26f * preview.alpha, 0), &region, x, y, r->width, r->height, radius);
	wld_fill_rounded(swc.backend->renderer, premultiplied(0.42f * preview.alpha, 255), &region, x + 2, y + 2, r->width - 4,
	                 r->height - 4, radius > 2 ? radius - 2 : radius);
	pixman_region32_fini(&region);
}

static void
damage_preview(void)
{
	pixman_region32_union_rect(&compositor.damage, &compositor.damage, preview.now.x, preview.now.y, preview.now.width,
	                           preview.now.height);
}

static int32_t
between(int32_t a, int32_t b, float t)
{
	return a + (int32_t)lroundf((float)(b - a) * t);
}

static int
step_preview(void *data)
{
	float t = (float)(get_time() - preview.start) / PREVIEW_MS, left;

	(void)data;
	if (t > 1 || accessibility_has(ACCESSIBILITY_REDUCE_MOTION) || !preview.timer)
		t = 1;
	left = 1 - t;
	damage_preview();
	preview.alpha = preview.alpha_from + (preview.alpha_to - preview.alpha_from) * t;
	// fast first, then slower
	t = 1 - left * left * left;
	preview.now.x = between(preview.from.x, preview.to.x, t);
	preview.now.y = between(preview.from.y, preview.to.y, t);
	preview.now.width = (uint32_t)between((int32_t)preview.from.width, (int32_t)preview.to.width, t);
	preview.now.height = (uint32_t)between((int32_t)preview.from.height, (int32_t)preview.to.height, t);
	damage_preview();
	schedule_updates(-1);
	if (left > 0)
		wl_event_source_timer_update(preview.timer, PREVIEW_STEP);
	return 0;
}

static void
start_preview(const struct swc_rectangle *to, float alpha)
{
	if (!preview.timer)
		preview.timer = wl_event_loop_add_timer(swc.event_loop, &step_preview, NULL);
	preview.from = preview.now;
	preview.to = *to;
	preview.alpha_from = preview.alpha;
	preview.alpha_to = alpha;
	preview.start = get_time();
	step_preview(NULL);
}

void
compositor_preview_show(struct compositor_view *view, const struct swc_rectangle *where)
{
	if (preview.alpha <= 0 || preview.view != view)
		preview.now = view->base.geometry;
	preview.view = view;
	start_preview(where, 1);
}

void
compositor_preview_hide(void)
{
	if (preview.alpha_to > 0)
		start_preview(&preview.to, 0);
}

bool
compositor_snaps_windows(void)
{
	return !(window_style & WINDOW_STYLE_NO_SNAP);
}

static void
draw_overlays(struct wld_renderer *renderer, const struct swc_rectangle *target_geom)
{
	int32_t tx = (int32_t)target_geom->width;
	int32_t ty = (int32_t)target_geom->height;

/* draw box as 4 rectangles with wld */
#define CLAMP_LOW(v, lo) ((v) < (lo) ? (lo) : (v))
#define CLAMP_HIGH(v, hi) ((v) > (hi) ? (hi) : (v))
#define DRAW_CLIPPED(rx, ry, rw, rh, clr)                                     \
	do {                                                                       \
		int32_t _x1 = CLAMP_LOW((rx), 0);                                      \
		int32_t _y1 = CLAMP_LOW((ry), 0);                                      \
		int32_t _x2 = CLAMP_HIGH((rx) + (int32_t)(rw), tx);                    \
		int32_t _y2 = CLAMP_HIGH((ry) + (int32_t)(rh), ty);                    \
		if (_x2 > _x1 && _y2 > _y1)                                            \
			wld_fill_rectangle(renderer, (clr), _x1, _y1,                      \
			                   (uint32_t)(_x2 - _x1), (uint32_t)(_y2 - _y1)); \
	} while (0)

	if (overlay.active && overlay.border_width > 0) {
		int32_t x = overlay.x - target_geom->x;
		int32_t y = overlay.y - target_geom->y;
		uint32_t w = overlay.width, h = overlay.height,
		         bw = overlay.border_width;

		if (w > 0 && h > 0) {
			if (bw > w) {
				bw = w;
			}
			if (bw > h) {
				bw = h;
			}

			DRAW_CLIPPED(x, y, (int32_t)w, (int32_t)bw, overlay.color);
			DRAW_CLIPPED(x, y + (int32_t)h - (int32_t)bw, (int32_t)w,
			             (int32_t)bw, overlay.color);
			DRAW_CLIPPED(x, y, (int32_t)bw, (int32_t)h, overlay.color);
			DRAW_CLIPPED(x + (int32_t)w - (int32_t)bw, y, (int32_t)bw,
			             (int32_t)h, overlay.color);
		}
	}

#undef DRAW_CLIPPED
#undef CLAMP_HIGH
#undef CLAMP_LOW
}

static void
renderer_repaint(struct target *target, pixman_region32_t *damage,
                 pixman_region32_t *base_damage, struct wl_list *views,
                 struct screen *screen)
{
	struct compositor_view *view;
	const struct swc_rectangle *target_geom = &target->view->geometry;

	DEBUG("Rendering to target { x: %d, y: %d, w: %u, h: %u }\n",
	      target->view->geometry.x, target->view->geometry.y,
	      target->view->geometry.width, target->view->geometry.height);

	wld_set_target_surface(swc.backend->renderer, target->surface);
	wld_set_density(swc.backend->renderer, target->density);

	if (pixman_region32_not_empty(base_damage)) {
		pixman_region32_translate(base_damage, -target->view->geometry.x,
		                          -target->view->geometry.y);
		wld_fill_region(swc.backend->renderer, DEFAULT_BG,
		                base_damage);
	}

	preview.drawn = preview.alpha <= 0;
	wl_list_for_each(view, views, link)
		view->shadow_drawn = false;
	wl_list_for_each_reverse(view, views, link)
	{
		if (view->visible && view->base.screens & target->mask && session_lock_allows(view)) {
			struct compositor_view *root = stack_root(view);

			if (!root->shadow_drawn && root->visible) {
				root->shadow_drawn = true;
				if (root == preview.view && !preview.drawn)
					draw_preview(target, damage);
				if (glass_pane(root, &(pixman_box32_t){ 0 }))
					repaint_blur(target, root, damage);
				repaint_shadow(target, root, damage);
			}
			repaint_view(target, view, damage);
		}
	}

	// its window has gone, or is on another screen
	if (!preview.drawn && !session_locked())
		draw_preview(target, damage);
	if (!session_locked())
		draw_overlays(swc.backend->renderer, target_geom);

	wld_flush(swc.backend->renderer);
}

static int
renderer_attach(struct compositor_view *view, struct wld_buffer *client_buffer)
{
	struct wld_buffer *buffer;
	uint32_t proxy_width, proxy_height;
	bool was_proxy = view->buffer != view->base.buffer;
	bool needs_proxy =
	    client_buffer && !(wld_capabilities(swc.backend->renderer, client_buffer) &
	                       WLD_CAPABILITY_READ);
	bool proxy_incompatible =
	    view->buffer && client_buffer &&
	    (view->buffer->format != client_buffer->format ||
	     view->buffer->width < client_buffer->width ||
	     view->buffer->height < client_buffer->height);

	if (client_buffer) {
		/* Create a proxy buffer if necessary (for example a hardware buffer
		 * backing a SHM buffer). */
		if (needs_proxy) {
			if (!was_proxy || proxy_incompatible) {
				DEBUG("Creating a proxy buffer\n");
				proxy_width = client_buffer->width;
				proxy_height = client_buffer->height;
				if (proxy_width <= UINT32_MAX - 255) {
					proxy_width = (proxy_width + 255) & ~255U;
				}
				if (proxy_height <= UINT32_MAX - 255) {
					proxy_height = (proxy_height + 255) & ~255U;
				}
				buffer = wld_create_buffer(
				    swc.backend->context, proxy_width, proxy_height,
				    client_buffer->format, WLD_FLAG_MAP);

				if (!buffer) {
					return -ENOMEM;
				}
			} else {
				/* Otherwise we can keep the original proxy buffer. */
				buffer = view->buffer;
			}
		} else {
			buffer = client_buffer;
		}
	} else {
		buffer = NULL;
	}

	/* If we no longer need a proxy buffer, or the original buffer is of a
	 * different size, destroy the old proxy image. */
	if (view->buffer &&
	    ((!needs_proxy && was_proxy) ||
	     (needs_proxy && was_proxy && proxy_incompatible))) {
		wld_buffer_unreference(view->buffer);
	}

	view->buffer = buffer;
	view->buffer_opaque_valid = false;

	return 0;
}

// what differs in the view's buffer from what the renderer knows, in the buffer's pixels
static void
changed_pixels(struct compositor_view *view, pixman_region32_t *pixels)
{
	struct wld_buffer *buffer = view->base.buffer;

	pixman_region32_init(pixels);
	region_to_pixels(pixels, &view->surface->state.damage, &view->source, plain_source(&view->source) ? 0 : 2);
	// another buffer that nobody said is different, or one of another size
	if (view->told != buffer && !pixman_region32_not_empty(&view->surface->state.damage))
		pixman_region32_union_rect(pixels, pixels, 0, 0, buffer->width, buffer->height);
	pixman_region32_intersect_rect(pixels, pixels, 0, 0, buffer->width, buffer->height);
}

void
compositor_prepare_view(struct view *base)
{
#ifdef ENABLE_GPU
	struct compositor_view *view = compositor_view(base);
	pixman_region32_t pixels;

	if (!view || !view->surface || !base->buffer || view->buffer != base->buffer)
		return;
	changed_pixels(view, &pixels);
	if (pixman_region32_not_empty(&pixels))
		wld_gl_prepare_content(swc.backend->renderer, view, base->buffer, &pixels,
		                       swc.active && view->visible && base->screens);
	pixman_region32_fini(&pixels);
#endif
}

static void
renderer_flush_view(struct compositor_view *view)
{
	struct wld_buffer *buffer = view->base.buffer;
	pixman_region32_t pixels;

	if (!buffer) {
		view->told = NULL;
#ifdef ENABLE_GPU
		wld_gl_set_content(swc.backend->renderer, view, NULL, NULL);
#endif
		return;
	}
	changed_pixels(view, &pixels);
	if (view->told_width != buffer->width || view->told_height != buffer->height) {
		view->has_clear = false;
		pixman_region32_clear(&view->opaque_unknown);
		pixman_region32_union_rect(&view->opaque_unknown, &view->opaque_unknown, 0, 0, buffer->width, buffer->height);
	}
	pixman_region32_union(&view->opaque_unknown, &view->opaque_unknown, &pixels);
	view->told = buffer;
	view->told_width = buffer->width, view->told_height = buffer->height;
	if (view->buffer == buffer) {
#ifdef ENABLE_GPU
		wld_gl_set_content(swc.backend->renderer, view, buffer, &pixels);
#endif
		pixman_region32_fini(&pixels);
		return;
	}
	wld_set_target_buffer(swc.shm->renderer, view->buffer);
	wld_copy_region(swc.shm->renderer, view->base.buffer, 0, 0, &pixels);
	pixman_region32_fini(&pixels);
	wld_flush(swc.shm->renderer);
}

/* }}} */

/* Surface Views {{{ */

/**
 * Adds the region below a view to the compositor's damaged region.
 */
static void
damage_below_view(struct compositor_view *view)
{
	pixman_region32_t damage_below;

	pixman_region32_init_with_extents(&damage_below, &view->extents);
	pixman_region32_union(&compositor.damage, &compositor.damage,
	                      &damage_below);
	pixman_region32_fini(&damage_below);
}

/**
 * Completely damages the surface and its border.
 */
static void
damage_view(struct compositor_view *view)
{
	damage_below_view(view);
	view->border.damaged_border1 = true;
	view->border.damaged_border2 = true;
}

static void
update_extents(struct compositor_view *view)
{
	int64_t total_border =
	    (int64_t)view->border.outwidth + (int64_t)view->border.inwidth;
	int64_t geom_x = view->base.geometry.x;
	int64_t geom_y = view->base.geometry.y;
	int64_t geom_w = view->base.geometry.width;
	int64_t geom_h = view->base.geometry.height;

	int64_t border_x1 = geom_x - total_border;
	int64_t border_y1 = geom_y - total_border;
	int64_t border_x2 = geom_x + geom_w + total_border;
	int64_t border_y2 = geom_y + geom_h + total_border;
	int64_t decor_x1 = geom_x - (int64_t)view->decor.left;
	int64_t decor_y1 = geom_y - (int64_t)view->decor.top;
	int64_t decor_x2 = geom_x + geom_w + (int64_t)view->decor.right;
	int64_t decor_y2 = geom_y + geom_h + (int64_t)view->decor.bottom;

	int64_t buffer_x1 = geom_x - view->buffer_offset_x;
	int64_t buffer_y1 = geom_y - view->buffer_offset_y;
	// base.buffer comes only after the first one is attached, a menu's shadow was cut off at the right and below
	int64_t buffer_x2 = buffer_x1 + (view->content_width ? view->content_width : (uint32_t)geom_w);
	int64_t buffer_y2 = buffer_y1 + (view->content_height ? view->content_height : (uint32_t)geom_h);

	view->extents.x1 = clamp_i32(MIN(MIN(MIN(border_x1, decor_x1), buffer_x1), geom_x - (int64_t)view->shadow));
	view->extents.y1 = clamp_i32(MIN(MIN(MIN(border_y1, decor_y1), buffer_y1), geom_y - (int64_t)view->shadow));
	view->extents.x2 = clamp_i32(MAX(MAX(MAX(border_x2, decor_x2), buffer_x2), geom_x + geom_w + (int64_t)view->shadow));
	view->extents.y2 = clamp_i32(MAX(MAX(MAX(border_y2, decor_y2), buffer_y2), geom_y + geom_h + (int64_t)view->shadow));

	if (view->extents.x2 < view->extents.x1) {
		view->extents.x2 = view->extents.x1;
	}
	if (view->extents.y2 < view->extents.y1) {
		view->extents.y2 = view->extents.y1;
	}

	/* Damage border. */
	view->border.damaged_border1 = true;
	view->border.damaged_border2 = true;
	view->decor.damaged = true;
}

static void schedule_updates(uint32_t screens);

// Settings turns window rounding and shadows on and off through this notification's state
#define WINDOW_STYLE_NOTIFICATION "org.puredarwin.WindowServer.windowstyle"
static int window_style_token = -1;

// the shadow's blur, offset and alpha ride in bytes 1, 2 and 3 of the state, 0 keeps the default
static uint32_t
window_style_byte(int shift, uint32_t fallback)
{
	uint32_t v = (uint32_t)(window_style >> shift) & 0xff;

	return v ? v : fallback;
}

void
compositor_apply_window_style(struct compositor_view *view)
{
	bool square = window_style & WINDOW_STYLE_SQUARE || (view->window && view->window->mode == WINDOW_MODE_FULLSCREEN);

	view->corner_radius = square ? 0 : WINDOW_CORNER_RADIUS;
	view->shadow = (window_style & WINDOW_STYLE_FLAT) ? 0 :
	    window_style_byte(8, WINDOW_SHADOW_BLUR) + window_style_byte(16, WINDOW_SHADOW_OFFSET);
}

static int
handle_window_style(int fd, uint32_t mask, void *data)
{
	struct compositor_view *view;
	int token;

	while (read(fd, &token, sizeof(token)) == sizeof(token))
		;
	if (notify_get_state(window_style_token, &window_style) != NOTIFY_STATUS_OK)
		return 0;
#ifdef __linux__
	// Panels without a managed window also need a fresh background.
	if (background_blur != glass_blur_radius(window_style)) {
		background_blur = glass_blur_radius(window_style);
		compositor_damage_all();
	}
#endif
	wl_list_for_each(view, &compositor.views, link) {
		if (!view->window)
			continue;
		// damage the old shadow, restyle, then damage the new extents
		damage_view(view);
		compositor_apply_window_style(view);
		update_extents(view);
		damage_view(view);
	}
	schedule_updates(-1);
	return 0;
}

static void
watch_window_style(void)
{
	int fd;

	if (notify_register_file_descriptor(WINDOW_STYLE_NOTIFICATION, &fd, 0, &window_style_token) != NOTIFY_STATUS_OK)
		return;
	// the handler drains every queued token, so a blocking read would stall the event loop on the last one
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	notify_get_state(window_style_token, &window_style);
#ifdef __linux__
	background_blur = glass_blur_radius(window_style);
#endif
	wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE, &handle_window_style, NULL);
}

static void
queued_update(void *data)
{
	compositor.update_queued = false;
	perform_update(data);
}

static void
schedule_updates(uint32_t screens)
{
	if (!compositor.update_queued)
		compositor.update_queued = wl_event_loop_add_idle(swc.event_loop, &queued_update, NULL) != NULL;

	if (screens == -1) {
		struct screen *screen;

		screens = 0;
		wl_list_for_each(screen, &swc.screens, link) screens |=
		    screen_mask(screen);
	}

	compositor.scheduled_updates |= screens;
}

void
compositor_damage_all(void)
{
	struct screen *screen;

	if (!compositor.initialized) {
		return;
	}

	if (compositor.updating) {
		compositor.damage_all_after_update = true;
		return;
	}

	wl_list_for_each(screen, &swc.screens, link)
	{
		pixman_region32_union_rect(
		    &compositor.damage, &compositor.damage, screen->base.geometry.x,
		    screen->base.geometry.y, screen->base.geometry.width,
		    screen->base.geometry.height);
	}

	schedule_updates(-1);
}

// a repaint with no new damage, for the cursor: the present redraws only where it was and where it is now
void
compositor_schedule_present(void)
{
	if (!compositor.initialized) {
		return;
	}

	schedule_updates(-1);
}

static void
overlay_damage_region(int32_t x, int32_t y, uint32_t width, uint32_t height,
                      uint32_t border_width)
{
	(void)border_width;
	pixman_region32_union_rect(&compositor.damage, &compositor.damage, x, y,
	                           width, height);
}

EXPORT void
swc_overlay_set_box(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                    uint32_t color, uint32_t border_width)
{
	int32_t x = x1 < x2 ? x1 : x2;
	int32_t y = y1 < y2 ? y1 : y2;
	uint32_t width = (uint32_t)abs(x2 - x1);
	uint32_t height = (uint32_t)abs(y2 - y1);

	if (border_width == 0) {
		border_width = 1;
	}

	if (overlay.active) {
		overlay_damage_region(overlay.x, overlay.y, overlay.width,
		                      overlay.height, overlay.border_width);
	}

	overlay.active = true;
	overlay.x = x;
	overlay.y = y;
	overlay.width = width;
	overlay.height = height;
	overlay.color = color;
	overlay.border_width = border_width;

	overlay_damage_region(overlay.x, overlay.y, overlay.width, overlay.height,
	                      overlay.border_width);
	schedule_updates(-1);
}

EXPORT void
swc_overlay_clear(void)
{
	if (!overlay.active) {
		return;
	}

	overlay_damage_region(overlay.x, overlay.y, overlay.width, overlay.height,
	                      overlay.border_width);
	overlay.active = false;
	schedule_updates(-1);
}

EXPORT void
swc_set_zoom(float level)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;
	bool was;

	level = level < 1 ? 1 : level > 10 ? 10 : level;
	if (compositor.zoom == level)
		return;
	was = compositor.zoom != 1;
	compositor.zoom = level;
#ifndef ENABLE_DRM
	if (was != (level != 1)) {
		fb_hide_cursor(level != 1);
		if (pointer)
			pointer_refresh_cursor(pointer);
	}
#else
	(void)was;
	(void)pointer;
#endif
	schedule_updates(-1);
}

EXPORT float
swc_get_zoom(void)
{
	return compositor.zoom;
}

static bool
update(struct view *base)
{
	struct compositor_view *view = (void *)base;

	if (!swc.active || !view->visible) {
		return false;
	}

	schedule_updates(view->base.screens);

	return true;
}

static int
attach(struct view *base, struct wld_buffer *buffer)
{
	struct compositor_view *view = (void *)base;
	struct surface *surface = view->surface;
	pixman_box32_t old_extents;
	pixman_region32_t old, new;
	uint32_t new_width, new_height;
	bool content_changed;
	int ret;

	if ((ret = renderer_attach(view, buffer)) < 0) {
		return ret;
	}

	/* Schedule updates on the screens the view was previously
	 * visible on. */
	update(&view->base);

	new_width = buffer ? buffer->width : 0;
	new_height = buffer ? buffer->height : 0;
	view->source = (struct wld_source){ 0, 0, 1, 1 };
	if (buffer && surface && surface->state.buffer == buffer)
		surface_content(surface, &new_width, &new_height, &view->source);
	content_changed = view->content_width != new_width || view->content_height != new_height;
	view->content_width = new_width;
	view->content_height = new_height;

	int32_t old_offset_x = view->buffer_offset_x, old_offset_y = view->buffer_offset_y;
	view->buffer_offset_x = 0;
	view->buffer_offset_y = 0;
	if (surface && surface->has_window_geometry && buffer) {
		if (surface->window_width > 0 && surface->window_height > 0) {
			new_width = (uint32_t)surface->window_width;
			new_height = (uint32_t)surface->window_height;
			view->buffer_offset_x = surface->window_x;
			view->buffer_offset_y = surface->window_y;
		}
	}

	bool resized = view_set_size(&view->base, new_width, new_height);
	if (resized || content_changed || old_offset_x != view->buffer_offset_x || old_offset_y != view->buffer_offset_y) {
		old_extents = view->extents;
		update_extents(view);

		if (view->visible) {
			// borders, decorations and shadow move inside the overlap too, so both extents are repainted
			pixman_region32_init_with_extents(&old, &old_extents);
			pixman_region32_init_with_extents(&new, &view->extents);
			pixman_region32_union(&new, &old, &new);
			pixman_region32_union(&compositor.damage, &compositor.damage, &new);
			pixman_region32_fini(&old);
			pixman_region32_fini(&new);
			view->border.damaged_border1 = true;
			view->border.damaged_border2 = true;
			view->decor.damaged = true;
			pixman_region32_clear(&view->clip);

			view_update_screens(&view->base);
			update(&view->base);
		}
	}

	return 0;
}

static bool
move(struct view *base, int32_t x, int32_t y)
{
	struct compositor_view *view = (void *)base;

	if (view->visible) {
		damage_below_view(view);
		update(&view->base);
	}

	if (view_set_position(&view->base, x, y)) {
		update_extents(view);

		if (view->visible) {
			/* Assume worst-case no clipping until we draw the next frame (in
			 * case the surface gets moved again before that). */
			pixman_region32_clear(&view->clip);

			view_update_screens(&view->base);
			damage_below_view(view);
			update(&view->base);
		}
	}

	return true;
}

static const struct view_impl view_impl = {
    .update = update,
    .attach = attach,
    .move = move,
};

struct wl_list *
compositor_views(void)
{
	return &compositor.views;
}

static void
update_pointer_focus(void *data);

static void
stacking_changed(void)
{
	// a window that opens, closes or moves in the order under a pointer that rests changes what it is over
	if (!compositor.focus_scheduled)
		compositor.focus_scheduled = wl_event_loop_add_idle(swc.event_loop, update_pointer_focus, NULL) != NULL;
#ifdef ENABLE_XWAYLAND
	xwm_stacking_changed();
#endif
}

static void
restack_view_for_layer(struct compositor_view *view, bool raise)
{
	struct compositor_view *other;
	struct wl_list *insert_after = &compositor.views;
	bool found_same = false;

	wl_list_for_each(other, &compositor.views, link)
	{
		if (other == view) {
			continue;
		}

		if (other->stack_layer > view->stack_layer) {
			insert_after = &other->link;
			continue;
		}

		if (other->stack_layer == view->stack_layer) {
			found_same = true;
			if (raise) {
				insert_after = other->link.prev;
			} else {
				insert_after = &other->link;
			}
			break;
		}

		insert_after = other->link.prev;
		break;
	}

	if (!found_same && !raise && insert_after == &compositor.views) {
		insert_after = compositor.views.prev;
		if (insert_after == &view->link) {
			insert_after = insert_after->prev;
		}
	}

	if (insert_after == &view->link) {
		insert_after = insert_after->prev;
	}

	wl_list_remove(&view->link);
	wl_list_insert(insert_after, &view->link);
	subsurface_restack(view->surface);
	stacking_changed();
}

static struct compositor_view *
view_at(int32_t x, int32_t y)
{
	struct compositor_view *view;
	struct swc_rectangle *geom;
	struct swc_rectangle buffer_geom;

	wl_list_for_each(view, &compositor.views, link)
	{
		if (!view->visible || !session_lock_allows(view)) {
			continue;
		}

		geom = &view->base.geometry;
		if (view->window) {
			if (!rectangle_contains_point(geom, x, y)) {
				continue;
			}
		} else if (view->base.buffer) {
			buffer_geom.x = geom->x - view->buffer_offset_x;
			buffer_geom.y = geom->y - view->buffer_offset_y;
			buffer_geom.width = view->content_width;
			buffer_geom.height = view->content_height;
			if (!rectangle_contains_point(&buffer_geom, x, y)) {
				continue;
			}
		} else if (!rectangle_contains_point(geom, x, y)) {
			continue;
		}

		if (pixman_region32_contains_point(&view->surface->state.input,
		                                   x - geom->x + view->buffer_offset_x,
		                                   y - geom->y + view->buffer_offset_y,
		                                   NULL)) {
			return view;
		}
	}

	return NULL;
}

// the view that takes input at a screen point, for grabs outside this file such as a drag
struct compositor_view *
compositor_view_at(int32_t x, int32_t y)
{
	return view_at(x, y);
}

static struct compositor_view *
window_view(struct compositor_view *view)
{
	while (view && !view->window && view->parent && view->parent != view) {
		view = view->parent;
	}
	return (view && view->window) ? view : NULL;
}

static struct wl_client *
view_client(struct compositor_view *view)
{
	return view && view->surface && view->surface->resource ? wl_resource_get_client(view->surface->resource) : NULL;
}

// the modal panel and floating panel levels, as CGWindowLevelForKey gives them
static bool
is_app_panel_level(int32_t level)
{
	return level == 8 || level == 3;
}

// the modal panel a click on this view goes to instead, AppKit keeps it key while it runs
static struct compositor_view *
modal_for_view(struct compositor_view *view)
{
	struct compositor_view *other;
	struct wl_client *client = view_client(view);

	if (!client || view->pd_level == 8)
		return NULL;
	wl_list_for_each(other, &compositor.views, link) {
		// AppKit hides a window by taking its picture away, the view stays visible
		if (other == view || !other->window || !other->visible || !other->base.buffer)
			continue;
		if (other->window->modal && other->parent == view)
			return other;
		if (other->pd_level == 8 && view_client(other) == client)
			return other;
	}
	return NULL;
}

// transient children and the app's panels go straight above a window raised under them
static void
raise_children(struct compositor_view *view)
{
	struct compositor_view *other, *tmp;
	struct wl_client *client = view_client(view);
	bool panel = is_app_panel_level(view->pd_level);

	wl_list_for_each_safe(other, tmp, &compositor.views, link) {
		if (other == view || !other->window || !other->visible)
			continue;
		if (other->parent != view &&
		    !(!panel && client && is_app_panel_level(other->pd_level) && view_client(other) == client))
			continue;
		wl_list_remove(&other->link);
		wl_list_insert(view->link.prev, &other->link);
		subsurface_restack(other->surface);
		damage_view(other);
	}
}

// a new window placed exactly over another one, such as a second Terminal started on its own, steps down and
// right until it lands clear, as macOS cascades, so the one under it stays visible
void
cascade_position(struct compositor_view *view, int32_t *x, int32_t *y)
{
	struct compositor_view *other;
	bool moved = true;

	for (int tries = 0; moved && tries < 32; tries++) {
		moved = false;
		wl_list_for_each(other, &compositor.views, link) {
			if (other == view || !other->window || !other->visible)
				continue;
			if (other->base.geometry.x == *x && other->base.geometry.y == *y) {
				*x += 26;
				*y += 26;
				moved = true;
				break;
			}
		}
	}
}

void
raise_window(struct compositor_view *view)
{
	struct compositor_view *other, *top_window;
	struct wl_list *insert_after;
	uint32_t screens;

	view = window_view(view);
	if (!view || !view->visible) {
		return;
	}
	stacking_changed();
	// a full screen window is above the bars and stays there
	if (view->stack_layer > STACK_LAYER_NORMAL) {
		compositor_view_set_stack_layer(view, view->stack_layer, true);
		raise_children(view);
		return;
	}

	top_window = NULL;
	insert_after = &compositor.views;
	wl_list_for_each(other, &compositor.views, link)
	{
		if (other == view) {
			continue;
		}

		if (!other->visible) {
			continue;
		}

		if (other->stack_layer > STACK_LAYER_NORMAL ||
		    other->always_top) {
			insert_after = &other->link;
			continue;
		}

		if (other->stack_layer < STACK_LAYER_NORMAL) {
			break;
		}

		if (other->window) {
			top_window = other;
			break;
		}
		insert_after = &other->link;
	}

	if (view == top_window) {
		raise_children(view);
		return;
	}

	screens = view->base.screens;

	wl_list_remove(&view->link);
	wl_list_insert(insert_after, &view->link);
	// the window's subsurfaces come along, left behind they would be drawn under it
	subsurface_restack(view->surface);
	raise_children(view);

	view->border.damaged_border1 = true;
	pixman_region32_union_rect(&compositor.damage, &compositor.damage,
	                           view->extents.x1, view->extents.y1,
	                           span_u32(view->extents.x1, view->extents.x2),
	                           span_u32(view->extents.y1, view->extents.y2));
	schedule_updates(screens);
}

void
raise_window_top(struct compositor_view *view)
{
	view->stack_layer = STACK_LAYER_OVERLAY;
	restack_view_for_layer(view, true);
	damage_view(view);
	schedule_updates(view->base.screens);
}

void
compositor_view_set_stack_layer(struct compositor_view *view, uint32_t layer,
	                            bool raise)
{
	if (view->stack_layer == layer) {
		if (raise) {
			restack_view_for_layer(view, true);
			damage_view(view);
			schedule_updates(view->base.screens);
		}
		return;
	}

	damage_view(view);
	view->stack_layer = layer;
	restack_view_for_layer(view, raise);
	damage_view(view);
	schedule_updates(view->base.screens);
}

EXPORT struct swc_window *
swc_window_at(int32_t x, int32_t y)
{
	struct compositor_view *view = window_view(view_at(x, y));

	return view ? &view->window->base : NULL;
}

static struct compositor_view *
view_for_window(struct swc_window *base)
{
	struct window *window;

	if (!base) {
		return NULL;
	}

	window = (struct window *)base;
	return window->view;
}

static struct compositor_view *
prev_window_view(struct compositor_view *view)
{
	struct wl_list *link;
	struct compositor_view *other;

	for (link = view->link.prev; link != &compositor.views; link = link->prev) {
		other = wl_container_of(link, other, link);

		if (other->visible && other->window) {
			return other;
		}
	}

	return NULL;
}

static struct compositor_view *
next_window_view(struct compositor_view *view)
{
	struct wl_list *link;
	struct compositor_view *other;

	for (link = view->link.next; link != &compositor.views; link = link->next) {
		other = wl_container_of(link, other, link);

		if (other->visible && other->window) {
			return other;
		}
	}

	return NULL;
}

static void
damage_views(struct compositor_view *a, struct compositor_view *b)
{
	uint32_t screens = a->base.screens | (b ? b->base.screens : 0);

	a->border.damaged_border1 = true;
	a->border.damaged_border2 = true;
	pixman_region32_union_rect(&compositor.damage, &compositor.damage,
	                           a->extents.x1, a->extents.y1,
	                           span_u32(a->extents.x1, a->extents.x2),
	                           span_u32(a->extents.y1, a->extents.y2));

	if (b) {
		b->border.damaged_border1 = true;
		b->border.damaged_border2 = true;
		pixman_region32_union_rect(&compositor.damage, &compositor.damage,
		                           b->extents.x1, b->extents.y1,
		                           span_u32(b->extents.x1, b->extents.x2),
		                           span_u32(b->extents.y1, b->extents.y2));
	}

	schedule_updates(screens);
}

EXPORT void
swc_window_stack(struct swc_window *window, int32_t direction)
{
	struct compositor_view *view = view_for_window(window);
	struct compositor_view *other = NULL;

	if (!view || !view->visible || direction == 0) {
		return;
	}

	if (direction < 0) {
		other = prev_window_view(view);
		if (!other) {
			return;
		}
		wl_list_remove(&view->link);
		wl_list_insert(other->link.prev, &view->link);
	} else {
		other = next_window_view(view);
		if (!other) {
			return;
		}
		wl_list_remove(&view->link);
		wl_list_insert(&other->link, &view->link);
	}

	damage_views(view, other);
	stacking_changed();
}

// the view stays with its role, but without the surface it has nothing to show
static void
handle_view_surface_destroy(struct wl_listener *listener, void *data)
{
	struct compositor_view *view = wl_container_of(listener, view, surface_destroy_listener);

	(void)data;
	wl_list_remove(&view->surface_destroy_listener.link);
	wl_list_init(&view->surface_destroy_listener.link);
	compositor_view_hide(view);
	view_attach(&view->base, NULL);
	surface_set_view(view->surface, NULL);
	view->surface = NULL;
}

struct compositor_view *
compositor_create_view(struct surface *surface)
{
	struct compositor_view *view;

	view = calloc(1, sizeof(*view));

	if (!view) {
		return NULL;
	}

	view_initialize(&view->base, &view_impl);
	view->surface = surface;
	view->buffer = NULL;
	view->buffer_opaque_valid = false;
	view->buffer_opaque = false;
	view->has_clear = false;
	view->told = NULL;
	view->told_width = view->told_height = 0;
	pixman_region32_init(&view->opaque_unknown);
	view->window = NULL;
	view->parent = NULL;
	view->buffer_offset_x = 0;
	view->buffer_offset_y = 0;
	view->visible = false;
	view->always_top = false;
	view->focus_on_click = false;
	view->on_screen_keyboard = false;
	view->slid = 0;
	view->corner_radius = 0;
	view->shadow = 0;
	view->shadow_drawn = false;
	view->stack_layer = STACK_LAYER_NORMAL;
	view->extents.x1 = 0;
	view->extents.y1 = 0;
	view->extents.x2 = 0;
	view->extents.y2 = 0;
	view->border.outwidth = 0;
	view->border.outcolor = 0x000000;
	view->border.damaged_border1 = false;
	view->border.inwidth = 0;
	view->border.incolor = 0x000000;
	view->border.damaged_border2 = false;
	view->decor.color = 0x000000;
	view->decor.top = 0;
	view->decor.right = 0;
	view->decor.bottom = 0;
	view->decor.left = 0;
	decor_view_initialize(view);
	view->decor.damaged = false;
	pixman_region32_init(&view->clip);
	wl_signal_init(&view->destroy_signal);
	view->surface_destroy_listener.notify = &handle_view_surface_destroy;
	wl_resource_add_destroy_listener(surface->resource, &view->surface_destroy_listener);
	surface_set_view(surface, &view->base);
	wl_list_insert(&compositor.views, &view->link);

	return view;
}

void
compositor_view_destroy(struct compositor_view *view)
{
	// the glass can outlast the window it was for
	if (preview.view == view)
		preview.view = NULL;
	struct compositor_view *other;

	wl_signal_emit(&view->destroy_signal, NULL);
	compositor_view_hide(view);
	// subsurface views outlive a parent whose role went away, they must not keep pointing at it
	wl_list_for_each(other, &compositor.views, link) {
		if (other->parent == view)
			other->parent = NULL;
		// a transient window outlives its parent window as a plain toplevel
		if (other->window && view->window && other->window->base.parent == &view->window->base)
			other->window->base.parent = NULL;
	}
	if (view->surface) {
		wl_list_remove(&view->surface_destroy_listener.link);
		surface_set_view(view->surface, NULL);
	}
#ifdef ENABLE_GPU
	wld_gl_set_content(swc.backend->renderer, view, NULL, NULL);
#endif
	pixman_region32_fini(&view->opaque_unknown);
	view_finalize(&view->base);
	decor_view_finalize(view);
	pixman_region32_fini(&view->clip);
	wl_list_remove(&view->link);
	free(view);
}

struct compositor_view *
compositor_view(struct view *view)
{
	return view->impl == &view_impl ? (struct compositor_view *)view : NULL;
}

void
compositor_view_set_parent(struct compositor_view *view,
                           struct compositor_view *parent)
{
	view->parent = parent;

	if (!parent) {
		return;
	}

	if (parent->visible && (!view->surface || !view->surface->subsurface || !parent->surface ||
	                        parent->surface->state.buffer)) {
		compositor_view_show(view);
	} else {
		compositor_view_hide(view);
	}
}

void
compositor_view_restack(struct compositor_view *view,
                        struct compositor_view *sibling, bool above)
{
	if (!view || !sibling || view == sibling) {
		return;
	}

	if (above) {
		if (view->link.next == &sibling->link) {
			return;
		}
		wl_list_remove(&view->link);
		wl_list_insert(sibling->link.prev, &view->link);
	} else {
		if (view->link.prev == &sibling->link) {
			return;
		}
		wl_list_remove(&view->link);
		wl_list_insert(&sibling->link, &view->link);
	}

	damage_views(view, sibling);
}

void
compositor_view_show(struct compositor_view *view)
{
	struct compositor_view *other;
	struct subsurface *subsurface;

	if (view->visible || !view->surface) {
		return;
	}

	subsurface = view->surface->subsurface;
	if (subsurface) {
		if (!subsurface->added || !view->surface->state.buffer) {
			return;
		}
	}

	view->visible = true;
	stacking_changed();
	view_update_screens(&view->base);

	if (view->window) {
		raise_window(view);
	}

	/* Assume worst-case no clipping until we draw the next frame (in case the
	 * surface gets moved before that. */
	pixman_region32_clear(&view->clip);
	damage_view(view);
	update(&view->base);

	wl_list_for_each(other, &compositor.views, link)
	{
		if (other->parent == view) {
			compositor_view_show(other);
		}
	}
}

void
compositor_view_hide(struct compositor_view *view)
{
	struct compositor_view *other;

	if (!view->visible) {
		return;
	}

	/* Update all the screens the view was on. */
	update(&view->base);
	damage_below_view(view);

	view_set_screens(&view->base, 0);
	view->visible = false;
	stacking_changed();

	wl_list_for_each(other, &compositor.views, link)
	{
		if (other->parent == view) {
			compositor_view_hide(other);
		}
	}
}

void
compositor_view_set_border_width(struct compositor_view *view,
                                 uint32_t outwidth, uint32_t inwidth)
{
	if (view->border.outwidth == outwidth && view->border.inwidth == inwidth) {
		return;
	}

	view->border.outwidth = outwidth;
	view->border.damaged_border1 = true;

	view->border.inwidth = inwidth;
	view->border.damaged_border2 = true;

	/* XXX: Damage above surface for transparent surfaces? */

	update_extents(view);
	update(&view->base);
}

void
compositor_view_set_border_color(struct compositor_view *view,
                                 uint32_t outcolor, uint32_t incolor)
{
	if (view->border.outcolor == outcolor && view->border.incolor == incolor) {
		return;
	}

	view->border.outcolor = outcolor;
	view->border.damaged_border1 = true;

	view->border.incolor = incolor;
	view->border.damaged_border2 = true;

	/* XXX: Damage above surface for transparent surfaces? */

	update(&view->base);
}

void
compositor_view_set_decor(struct compositor_view *view,
                            const struct swc_decor *decor)
{
	/* decor_view_set() could shrink or remove the decoration, so wedamage the old
	 * extents before they are replaced */
	if (view->visible) {
		damage_below_view(view);
	}

	decor_view_set(view, decor);
	update_extents(view);
	update(&view->base);
}

void
compositor_view_damage_decor(struct compositor_view *view)
{
	if (!view->decor.top && !view->decor.right && !view->decor.bottom &&
	    !view->decor.left) {
		return;
	}

	decor_view_damage(view);
	update(&view->base);
}

/* }}} */

static void
calculate_damage(void)
{
	struct compositor_view *view;
	struct swc_rectangle *geom;
	pixman_region32_t surface_opaque, *surface_damage;

	pixman_region32_clear(&compositor.opaque);
	pixman_region32_init(&surface_opaque);

	/* Go through views top-down to calculate clipping regions. */
	wl_list_for_each(view, &compositor.views, link)
	{
		if (!view->visible || !session_lock_allows(view)) {
			continue;
		}

		geom = &view->base.geometry;
		pixman_region32_t view_region;

		pixman_region32_init_rect(&view_region, geom->x, geom->y, geom->width,
		                          geom->height);
		clip_to_subsurface_parent(view, &view_region);

		/* Clip the surface by the opaque region covering it. */
		pixman_region32_copy(&view->clip, &compositor.opaque);

		/* Translate the opaque region to global coordinates. */
		pixman_region32_copy(&surface_opaque, &view->surface->state.opaque);
		if (view->surface->state.faded)
			pixman_region32_clear(&surface_opaque);
		pixman_region32_translate(&surface_opaque,
		                          geom->x - view->buffer_offset_x,
		                          geom->y - view->buffer_offset_y);
		pixman_region32_intersect(&surface_opaque, &surface_opaque,
		                          &view_region);
		if (stack_root(view)->corner_radius) {
			pixman_region32_t corners;

			corner_region(stack_root(view), &corners);
			pixman_region32_subtract(&surface_opaque, &surface_opaque, &corners);
			pixman_region32_fini(&corners);
		}

		/* Add the surface's opaque region to the accumulated opaque region. */
		pixman_region32_union(&compositor.opaque, &compositor.opaque,
		                      &surface_opaque);

		surface_damage = &view->surface->state.damage;

		if (pixman_region32_not_empty(surface_damage) || view->told != view->base.buffer) {
			view->buffer_opaque_valid = false;
			renderer_flush_view(view);

			/* Translate surface damage to global coordinates. */
			pixman_region32_translate(surface_damage,
			                          geom->x - view->buffer_offset_x,
			                          geom->y - view->buffer_offset_y);

			/* Add the surface damage to the compositor damage. */
			pixman_region32_union(&compositor.damage, &compositor.damage,
			                      surface_damage);
			pixman_region32_clear(surface_damage);
		}

		/* redraw entire thingy if border or decor changed */
		if (view->border.damaged_border1 || view->border.damaged_border2 ||
		    view->decor.damaged) {
			pixman_region32_t border_region;

			pixman_region32_init_with_extents(&border_region, &view->extents);

			pixman_region32_subtract(&border_region, &border_region,
			                         &view_region);

			pixman_region32_union(&compositor.damage, &compositor.damage,
			                      &border_region);

			pixman_region32_fini(&border_region);

			view->border.damaged_border1 = false;
			view->border.damaged_border2 = false;
			view->decor.damaged = false;
		}

		pixman_region32_fini(&view_region);
	}

	// damage touching a blurred area repaints all of it, the blur reads the whole area below and its own reach around it:
	// left alone, the last frame's shadow and windows around it would get into the glass
	wl_list_for_each(view, &compositor.views, link)
	{
		pixman_region32_t blur, touched;

		if (!view->visible || !pixman_region32_not_empty(&view->surface->state.blur))
			continue;
		geom = &view->base.geometry;
		pixman_region32_init(&blur);
		pixman_region32_copy(&blur, &view->surface->state.blur);
		pixman_region32_translate(&blur, geom->x - view->buffer_offset_x, geom->y - view->buffer_offset_y);
		pixman_region32_intersect_rect(&blur, &blur, geom->x, geom->y, geom->width, geom->height);
		if (background_blur && pixman_region32_not_empty(&blur)) {
			pixman_box32_t b = *pixman_region32_extents(&blur);
			int32_t reach = (int32_t)background_blur;

			pixman_region32_union_rect(&blur, &blur, b.x1 - reach, b.y1 - reach,
			                           (uint32_t)(b.x2 - b.x1 + 2 * reach), (uint32_t)(b.y2 - b.y1 + 2 * reach));
		}
		pixman_region32_init(&touched);
		pixman_region32_intersect(&touched, &blur, &compositor.damage);
		if (pixman_region32_not_empty(&touched))
			pixman_region32_union(&compositor.damage, &compositor.damage, &blur);
		pixman_region32_fini(&touched);
		pixman_region32_fini(&blur);
	}

	pixman_region32_fini(&surface_opaque);
}

// the pointer is over the same spot of the screen zoomed or not, so moving it to an edge shows what is there
static void
zoom_offset(struct screen *screen, int32_t *x, int32_t *y)
{
	const struct swc_rectangle *geom = &screen->base.geometry;
	struct pointer *pointer = swc.seat->pointer;

	*x = (int32_t)lround((wl_fixed_to_double(pointer->x) - geom->x) * screen->scale * (compositor.zoom - 1));
	*y = (int32_t)lround((wl_fixed_to_double(pointer->y) - geom->y) * screen->scale * (compositor.zoom - 1));
}

static bool
pointer_on_screen(struct screen *screen)
{
	return swc.seat && swc.seat->pointer &&
	       rectangle_contains_point(&screen->base.geometry, wl_fixed_to_int(swc.seat->pointer->x),
	                                wl_fixed_to_int(swc.seat->pointer->y));
}

// a region of the composite as the finished picture shows it, with the pixels mixed at its edges
static void
zoom_region(pixman_region32_t *out, pixman_region32_t *in, float zoom, int32_t x, int32_t y,
            uint32_t width, uint32_t height)
{
	int count;
	pixman_box32_t *boxes = pixman_region32_rectangles(in, &count);
	int mixed = zoom == 1 ? 0 : 1;

	for (int i = 0; i < count; i++) {
		int32_t x1 = (int32_t)floorf(boxes[i].x1 * zoom) - x - mixed, x2 = (int32_t)ceilf(boxes[i].x2 * zoom) - x + mixed;
		int32_t y1 = (int32_t)floorf(boxes[i].y1 * zoom) - y - mixed, y2 = (int32_t)ceilf(boxes[i].y2 * zoom) - y + mixed;

		pixman_region32_union_rect(out, out, x1, y1, x2 - x1, y2 - y1);
	}
	pixman_region32_intersect_rect(out, out, 0, 0, width, height);
}

// a region of a width x height picture after turning it
static void
turn_region(pixman_region32_t *region, int transform, uint32_t width, uint32_t height)
{
	int count;
	pixman_box32_t *boxes = pixman_region32_rectangles(region, &count);
	pixman_region32_t turned;

	if (transform == 0)
		return;
	pixman_region32_init(&turned);
	for (int i = 0; i < count; i++) {
		pixman_box32_t b = wld_turn_box(boxes[i], transform, (int32_t)width, (int32_t)height);

		pixman_region32_union_rect(&turned, &turned, b.x1, b.y1, (uint32_t)(b.x2 - b.x1), (uint32_t)(b.y2 - b.y1));
	}
	pixman_region32_copy(region, &turned);
	pixman_region32_fini(&turned);
}

#ifndef ENABLE_DRM
// the cursor magnified with the rest, clipped to what is being drawn
static void
zoom_draw_cursor(struct target *target, struct screen *screen, pixman_region32_t *paint)
{
	const struct swc_rectangle *c = &target->zoom_cursor;
	pixman_region32_t region;

	if (c->width == 0)
		return;
	pixman_region32_init(&region);
	pixman_region32_intersect_rect(&region, paint, c->x, c->y, c->width, c->height);
	if (pixman_region32_not_empty(&region))
		wld_draw_scaled(swc.backend->renderer, swc.seat->pointer->cursor.buffer, target->zoom, -c->x, -c->y,
		                &region, true);
	pixman_region32_fini(&region);
}

static void
zoom_place_cursor(struct target *target, struct screen *screen)
{
	struct pointer *pointer = swc.seat->pointer;
	struct view *view = &pointer->cursor.view;

	target->zoom_cursor = (struct swc_rectangle){ 0 };
	if (!view->buffer)
		return;
	target->zoom_cursor.x = (int32_t)lroundf((view->geometry.x - screen->base.geometry.x) * target->zoom) - target->zoom_x;
	target->zoom_cursor.y = (int32_t)lroundf((view->geometry.y - screen->base.geometry.y) * target->zoom) - target->zoom_y;
	target->zoom_cursor.width = (uint32_t)ceilf(pointer->cursor.buffer->width * target->zoom);
	target->zoom_cursor.height = (uint32_t)ceilf(pointer->cursor.buffer->height * target->zoom);
}
#endif

// whether the display shows something else than the composite as it is
static bool
needs_finish(struct target *target, struct screen *screen)
{
	return screen->transform != 0 || target->density != screen->scale || (compositor.zoom != 1 && pointer_on_screen(screen));
}

// draws the magnified or turned picture of a screen that was just composited and turns damage, what changed in the
// composite, into what changed on the display. False when the display shows the composite as it is
static bool
target_finish(struct target *target, struct screen *screen, pixman_region32_t *damage)
{
	bool zoomed = compositor.zoom != 1 && pointer_on_screen(screen), drawn;
	float zoom = screen->scale / target->density * (zoomed ? compositor.zoom : 1);
	int transform = screen->transform, back = (4 - transform) & 3;
	uint32_t width, height, display_width, display_height;
	struct wld_buffer *world;
	pixman_region32_t *paint, upright;
	int32_t x = 0, y = 0;

	// the upright picture, and the display's own way of looking at it
	screen_pixels(screen, &width, &height);
	display_width = transform & 1 ? height : width, display_height = transform & 1 ? width : height;

	if (!needs_finish(target, screen))
		goto unfinished;
	if (!target->zoom_surface && !(target->zoom_surface = screen_surface(screen, display_width, display_height)))
		goto failed;

	if (zoomed)
		zoom_offset(screen, &x, &y);
	pixman_region32_clear(damage);
	if (!target->finished || target->zoom != zoom || target->zoom_x != x || target->zoom_y != y)
		pixman_region32_union_rect(damage, damage, 0, 0, width, height);
	else
		zoom_region(damage, &target->zoom_damage, target->zoom, x, y, width, height);
#ifndef ENABLE_DRM
	pixman_region32_union_rect(damage, damage, target->zoom_cursor.x, target->zoom_cursor.y,
	                           target->zoom_cursor.width, target->zoom_cursor.height);
#endif
	target->finished = true;
	target->zoom = zoom;
	target->zoom_x = x, target->zoom_y = y;
#ifndef ENABLE_DRM
	zoom_place_cursor(target, screen);
	pixman_region32_union_rect(damage, damage, target->zoom_cursor.x, target->zoom_cursor.y,
	                           target->zoom_cursor.width, target->zoom_cursor.height);
#endif
	pixman_region32_intersect_rect(damage, damage, 0, 0, width, height);
	pixman_region32_clear(&target->zoom_damage);
	turn_region(damage, transform, width, height);

	// the composite is only read from, so it is free again once the finished one is drawn
	world = wld_surface_take(target->surface);
	paint = wld_surface_damage(target->zoom_surface, damage);
	pixman_region32_init(&upright);
	if (paint)
		pixman_region32_copy(&upright, paint);
	turn_region(&upright, back, display_width, display_height);
	drawn = world && paint && wld_set_target_surface(swc.backend->renderer, target->zoom_surface) &&
	        wld_draw_turned(swc.backend->renderer, world, target->zoom, x, y, &upright, false, transform);
#ifndef ENABLE_DRM
	if (drawn)
		zoom_draw_cursor(target, screen, &upright);
#endif
	pixman_region32_fini(&upright);
	wld_flush(swc.backend->renderer);
	if (world)
		wld_surface_release(target->surface, world);
	if (drawn)
		return true;
failed:
	fprintf(stderr, "neuswc: the renderer cannot zoom or turn the screen\n");
	if (compositor.zoom != 1)
		swc_set_zoom(1);
	compositor_damage_all();

unfinished:
	// the first frame after a zoom is a whole one
	if (target->finished)
		pixman_region32_union_rect(damage, damage, 0, 0, width, height);
	target->finished = false;
	target->zoom_cursor = (struct swc_rectangle){ 0 };
	pixman_region32_clear(&target->zoom_damage);
	return false;
}

#ifdef ENABLE_DRM
// whether what is in front covers the whole screen and wants its frames at once
static bool
wants_tearing(struct screen *screen)
{
	const struct swc_rectangle *geom = &screen->base.geometry;
	struct compositor_view *view;

	if (window_style & WINDOW_STYLE_NO_TEARING || session_locked() || overlay.active)
		return false;
	wl_list_for_each(view, &compositor.views, link)
	{
		const struct swc_rectangle *at = &view->base.geometry;

		if (!view->visible || !(view->base.screens & screen_mask(screen)))
			continue;
		return view->surface->state.tearing && at->x <= geom->x && at->y <= geom->y &&
		       at->x + (int32_t)at->width >= geom->x + (int32_t)geom->width &&
		       at->y + (int32_t)at->height >= geom->y + (int32_t)geom->height;
	}
	return false;
}
#endif

static void
update_screen(struct screen *screen)
{
	struct target *target;
	const struct swc_rectangle *geom = &screen->base.geometry;
	pixman_region32_t damage, *total_damage;

	if (!(compositor.scheduled_updates & screen_mask(screen))) {
		return;
	}

	if (!(target = target_get(screen))) {
		return;
	}
#ifndef ENABLE_DRM
	fb_frame_begin();
#endif

	pixman_region32_t changed;
	bool renewed = renew_buffers(target, screen);
	uint32_t width, height;

	// laid out anew, and the last frame of the old layout is still on its way: all of it is drawn after that
	if (target->renew && compositor.pending_flips & screen_mask(screen))
		return;
	screen_pixels(screen, &width, &height);
	if (target->density != screen->scale)
		width = geom->width, height = geom->height;
	const struct wld_source to_pixels = { 0, 0, target->density, target->density };

	pixman_region32_init(&damage);
	pixman_region32_init(&changed);
	pixman_region32_intersect_rect(&damage, &compositor.damage, geom->x,
	                               geom->y, geom->width, geom->height);
	pixman_region32_translate(&damage, -geom->x, -geom->y);
	// a pixel between two units shows some of both
	region_to_pixels(&changed, &damage, &to_pixels, target->density == 1 ? -1 : 2);
	if (renewed)
		pixman_region32_union_rect(&changed, &changed, 0, 0, width, height);
	pixman_region32_intersect_rect(&changed, &changed, 0, 0, width, height);
	if (target->finished || needs_finish(target, screen))
		pixman_region32_union(&target->zoom_damage, &target->zoom_damage, &changed);
	pixman_region32_union(&target->unsent, &target->unsent, &changed);
	total_damage = wld_surface_damage(target->surface, &changed);

	/* Don't repaint the screen if it is waiting for a page flip. */
	if (compositor.pending_flips & screen_mask(screen)) {
		pixman_region32_fini(&damage);
		pixman_region32_fini(&changed);
		return;
	}

	pixman_region32_t base_damage;
	region_to_units(&damage, total_damage, target->density);
	pixman_region32_translate(&damage, geom->x, geom->y);
	pixman_region32_init(&base_damage);
	pixman_region32_subtract(&base_damage, &damage, &compositor.opaque);
	static int trace = -1;
	if (trace < 0)
		trace = getenv("ARGON_GFX_TRACE") != NULL;
	if (trace)
		fprintf(stderr, "ARGON-GL repaint\n");
#ifdef ENABLE_GPU
	// input is handled while the GPU draws, the frame goes to the display when its fence is reached
	bool fenced = (screen->card->cursor_with_frames || screen->card != swc.drm->main) &&
	              wld_gl_set_fenced(swc.backend->renderer, true);
#endif
	if (target->fetched)
		wld_gl_set_changed(swc.backend->renderer, target->surface, &target->unsent);
	renderer_repaint(target, &damage, &base_damage, &compositor.views,
	                 screen);
	wld_gl_set_changed(swc.backend->renderer, NULL, NULL);
	pixman_region32_clear(&target->unsent);
	if (trace)
		fprintf(stderr, "ARGON-GL repainted\n");
	pixman_region32_fini(&damage);
	pixman_region32_fini(&base_damage);
#ifdef ENABLE_GPU
	// the display keeps what it shows, and the whole screen is drawn again by whatever took over
	if (gpu_check()) {
		pixman_region32_fini(&changed);
		return;
	}
#endif

	// the scanout copy only needs what changed this frame
	struct wld_surface *shown = target->surface;

	if ((target->finished || needs_finish(target, screen)) && target_finish(target, screen, &changed))
		shown = target->zoom_surface;
#ifndef ENABLE_DRM
	fb_set_damage(&changed);
#endif
#ifdef ENABLE_DRM
	screen->planes.primary.tear = wants_tearing(screen);
#endif
#ifdef ENABLE_GPU
	if (fenced) {
		screen->planes.primary.fence = wld_gl_fence(swc.backend->renderer);
		wld_gl_set_fenced(swc.backend->renderer, false);
	}
#endif
	switch (target_swap_buffers(target, shown)) {
	case -EACCES:
		/* If we get an EACCES, it is because this session is being deactivated,
		 * but we haven't yet received the deactivate signal from swc-launch. */
		swc_deactivate();
		break;
	case 0:
		compositor.pending_flips |= screen_mask(screen);
		target->locked = session_locked();
		screencopy_repainted(screen, &changed);
		break;
	}
	pixman_region32_fini(&changed);
}

// With ARGON_HOLD_PICTURE the display keeps what it shows, the startup picture or the login screen's last one, until a window
// covers it and the file the variable names is gone. Eight seconds at most
static int held = -1;
static struct wl_event_source *hold_timer;

static void perform_update(void *data);

static bool
covered(void)
{
	struct compositor_view *view;
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link) {
		const struct swc_rectangle *s = &screen->base.geometry;
		bool found = false;

		wl_list_for_each(view, &compositor.views, link) {
			const struct swc_rectangle *g = &view->base.geometry;

			// one that slid up has the on-screen keyboard below it
			if (view->visible && view->buffer && g->x <= s->x && g->y <= s->y && g->x + (int32_t)g->width >= s->x + (int32_t)s->width &&
			    g->y + view->slid + (int32_t)g->height >= s->y + (int32_t)s->height)
				found = true;
		}
		if (!found)
			return false;
	}
	return true;
}

static int
look_again(void *data)
{
	(void)data;
	perform_update(NULL);
	return 0;
}

bool
compositor_holds_picture(void)
{
	return held > 0;
}

static bool
holding_picture(void)
{
	static uint32_t since;
	static bool gave_up;
	const char *until = getenv("ARGON_HOLD_PICTURE");
	bool file, cover;
	struct screen *screen;

	if (held < 0) {
		held = until != NULL;
		since = get_time();
	}
	if (!until)
		return false;
	file = until[0] == '/';
	if (!held) {
		// the login screen's last picture stays too, when its program has ended and we have not yet
		if (file)
			return false;
		cover = covered();
		if (cover)
			gave_up = false;
		if (cover || gave_up)
			return false;
		held = 1;
		since = get_time();
	}
	if (get_time() - since < 8000 && !(covered() && (!file || access(until, F_OK) != 0))) {
		if (!hold_timer)
			hold_timer = wl_event_loop_add_timer(swc.event_loop, &look_again, NULL);
		if (hold_timer) {
			wl_event_source_timer_update(hold_timer, 8);
			return true;
		}
	}
	gave_up = !covered();
	held = 0;
	wl_list_for_each(screen, &swc.screens, link)
		if (screen->planes.cursor)
			view_update(&screen->planes.cursor->view);
	return false;
}

static void
perform_update(void *data)
{
	struct screen *screen;
	uint32_t updates = compositor.scheduled_updates & ~compositor.pending_flips;

	if (!swc.active || !updates) {
		return;
	}
	if (holding_picture()) {
		return;
	}
	if (session_lock_holds_picture()) {
		// nothing else asks for this frame again
		if (!hold_timer)
			hold_timer = wl_event_loop_add_timer(swc.event_loop, &look_again, NULL);
		if (hold_timer) {
			wl_event_source_timer_update(hold_timer, 4);
			return;
		}
	}

	DEBUG("Performing update\n");

	compositor.updating = true;
	calculate_damage();

	wl_list_for_each(screen, &swc.screens, link) update_screen(screen);

	/* XXX: Should assert that all damage was covered by some output */
	pixman_region32_clear(&compositor.damage);
	compositor.scheduled_updates &= ~updates;
	compositor.updating = false;

	if (compositor.damage_all_after_update) {
		compositor.damage_all_after_update = false;
		compositor_damage_all();
	}
}

// the window whose title strip is under the point, if nothing above it covers the point
static struct compositor_view *
strip_at(int32_t x, int32_t y)
{
	struct compositor_view *view;

	wl_list_for_each(view, &compositor.views, link) {
		const struct swc_rectangle *g = &view->base.geometry;

		if (!view->visible || !session_lock_allows(view))
			continue;
		if (view->window && view->window->frame.height &&
		    x >= g->x && x < g->x + (int32_t)g->width &&
		    y >= g->y - (int32_t)view->window->frame.height && y < g->y)
			return view;
		if (rectangle_contains_point(g, x, y))
			return NULL;
	}
	return NULL;
}

// how far outside a framed window its resize edges reach, and how far a corner runs along them
#define EDGE_WIDTH 6
#define CORNER_LENGTH 16

// the window with a title strip whose outside edge is under the point, and which edges those are.
// its client has no part in the frame, so resizing by the edges is done here
static struct compositor_view *
edge_at(int32_t x, int32_t y, uint32_t *edges)
{
	struct compositor_view *view;

	wl_list_for_each(view, &compositor.views, link) {
		const struct swc_rectangle *g = &view->base.geometry;
		struct window *window = view->window;
		int32_t strip = window ? (int32_t)window->frame.height : 0;
		int32_t left = g->x, top = g->y - strip, right = g->x + (int32_t)g->width, bottom = g->y + (int32_t)g->height;

		if (!view->visible || !session_lock_allows(view))
			continue;
		if (x >= left && x < right && y >= top && y < bottom)
			return NULL;
		if (!strip || window->mode != WINDOW_MODE_STACKED || x < left - EDGE_WIDTH || x >= right + EDGE_WIDTH ||
		    y < top - EDGE_WIDTH || y >= bottom + EDGE_WIDTH)
			continue;

		bool wide = !window->base.max_width || window->base.max_width > window->base.min_width;
		bool high = !window->base.max_height || window->base.max_height > window->base.min_height;

		*edges = 0;
		if (wide)
			*edges |= x < left + CORNER_LENGTH ? SWC_WINDOW_EDGE_LEFT : x >= right - CORNER_LENGTH ? SWC_WINDOW_EDGE_RIGHT : 0;
		if (high)
			*edges |= y < top + CORNER_LENGTH ? SWC_WINDOW_EDGE_TOP : y >= bottom - CORNER_LENGTH ? SWC_WINDOW_EDGE_BOTTOM : 0;
		return *edges ? view : NULL;
	}
	return NULL;
}

static void
update_pointer_focus(void *data)
{
	(void)data;
	compositor.focus_scheduled = false;
	if (swc.seat && swc.seat->pointer)
		handle_motion(&pointer_handler, 0, swc.seat->pointer->x, swc.seat->pointer->y);
}

bool
handle_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t fx,
              wl_fixed_t fy)
{
	static uint32_t shown_edges;
	uint32_t edges = 0;
	int32_t x = wl_fixed_to_int(fx), y = wl_fixed_to_int(fy);

	/* If buttons are pressed, don't change pointer focus. */
	if (swc.seat->pointer->buttons.size > 0) {
		return false;
	}

	// over a title strip or a resize edge no client has the pointer, the cursor is ours
	struct compositor_view *edge = edge_at(x, y, &edges);
	struct compositor_view *view = edge || strip_at(x, y) ? NULL : view_at(x, y);

	if (edges != shown_edges && !edges)
		pointer_set_edge_cursor(swc.seat->pointer, 0);
	pointer_set_focus(swc.seat->pointer, view);
	if (edges != shown_edges && edges)
		pointer_set_edge_cursor(swc.seat->pointer, edges);
	shown_edges = edges;

	return false;
}

bool
compositor_owns_point(int32_t x, int32_t y)
{
	uint32_t edges = 0;

	return edge_at(x, y, &edges) || strip_at(x, y);
}

void
compositor_touched(struct compositor_view *view)
{
	if (view->focus_on_click)
		keyboard_set_focus(swc.seat->keyboard, view);
	if (view->window)
		window_clicked(view->window);
	raise_window(view);
}

#ifdef __linux__
// tells open menus which program was pressed on. A press elsewhere closes them, and no other program hears of it
static void
announce_press(struct compositor_view *view)
{
	static int token = -1;
	pid_t pid = 0;

	if (token < 0 && notify_register_check("org.puredarwin.pointer.pressed", &token) != 0) {
		token = -1;
		return;
	}
	if (view && view->surface)
		wl_client_get_credentials(wl_resource_get_client(view->surface->resource), &pid, NULL, NULL);
	notify_set_state(token, (uint64_t)pid);
	notify_post("org.puredarwin.pointer.pressed");
}
#endif

static bool
handle_button(struct pointer_handler *handler, uint32_t time,
              struct button *button, uint32_t state)
{
	(void)handler;
	(void)time;
	(void)button;

	if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
		return false;
	}

	int32_t x = wl_fixed_to_int(swc.seat->pointer->x);
	int32_t y = wl_fixed_to_int(swc.seat->pointer->y);
	uint32_t edges = 0;
	struct compositor_view *edge = edge_at(x, y, &edges);
	struct compositor_view *strip = edge ? NULL : strip_at(x, y);

#ifdef __linux__
	announce_press(edge ? edge : strip ? strip : swc.seat->pointer->focus.view);
#endif
#ifdef ENABLE_XWAYLAND
	if (swc.seat->pointer->buttons.size == sizeof(*button))
		xwm_press_outside(time);
#endif

	if (edge && button->press.value == 0x110) {
		pointer_set_focus(swc.seat->pointer, NULL);
		window_clicked(edge->window);
		raise_window(edge);
		button->handler = &pointer_handler;
		window_begin_resize(edge->window, edges, button);
		return false;
	}

	// a press on a title strip focuses and raises its window, then is a button or a move.
	// the compositor owns the button first so a move hands its release back here and ends,
	// and false keeps pointer_handle_button from taking the button back off the move
	if (strip) {
		// one that never gets the keyboard has no first press either
		bool focused = swc.seat->keyboard->focus.view == strip || strip->window->base.no_focus;

		pointer_set_focus(swc.seat->pointer, NULL);
		window_clicked(strip->window);
		raise_window(strip);
		button->handler = &pointer_handler;
		pd_decoration_button(strip->window, button, x, y, focused);
		for (struct compositor_view *dialog = modal_for_view(strip); dialog; dialog = modal_for_view(dialog))
			window_clicked(dialog->window);
		return false;
	}

	struct compositor_view *view = view_at(x, y);

	// SWC_INPUT_TRACE=1: which surface and client a press goes to
	if (getenv("SWC_INPUT_TRACE")) {
		pid_t pid = 0;

		if (view && view->surface && view->surface->resource)
			wl_client_get_credentials(wl_resource_get_client(view->surface->resource), &pid, NULL, NULL);
		fprintf(stderr, "neuswc: press at %d,%d view %p window %p surface %p pid %d geom %d,%d %ux%u parent %p\n", x, y, (void *)view,
		        view ? (void *)view->window : NULL, view ? (void *)view->surface : NULL, (int)pid,
		        view ? view->base.geometry.x : 0, view ? view->base.geometry.y : 0,
		        view ? view->base.geometry.width : 0, view ? view->base.geometry.height : 0, view ? (void *)view->parent : NULL);
	}
	pointer_set_focus(swc.seat->pointer, view);
	if (view && view->focus_on_click)
		keyboard_set_focus(swc.seat->keyboard, view);
	if (view && view->window)
		window_clicked(view->window);
	raise_window(view);

	// while the app runs a modal panel, a click on its other windows gives the panel front and focus back
	struct compositor_view *clicked = window_view(view);
	struct compositor_view *modal = clicked ? modal_for_view(clicked) : NULL;

	// a dialog can have a dialog of its own
	for (; modal; modal = modal_for_view(modal)) {
		window_clicked(modal->window);
		raise_window(modal);
	}

	return false;
}

static void
handle_terminate(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		wl_display_terminate(swc.display);
	}
}

// Command (the Windows key on a PC keyboard) with Space opens Lookout, the menu bar's search, as
// Spotlight's shortcut does on a Mac. MenuBar watches the notification
static void
handle_lookout(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	(void)data, (void)time, (void)value;
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
		notify_post("org.puredarwin.lookout.toggle");
}

#ifdef __linux__
// the lock program watches it. Windows key and L as on other PCs, or a key made for it
static void
handle_lock(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	(void)data, (void)time, (void)value;
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
		notify_post("org.puredarwin.screen.lock");
}
#endif

#ifdef __linux__
// the menu bar opens its Force Quit window
static void
handle_force_quit(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	(void)data, (void)time, (void)value;
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
		notify_post("org.puredarwin.forcequit");
}

// and System Monitor
static void
handle_monitor(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	(void)data, (void)time, (void)value;
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
		notify_post("org.argonix.monitor");
}

// pictures of the screen, the menu bar starts Screenshot
// F11 for every program: the whole display the window is on, without the bars, and back. A dialog takes its window along
static void
handle_fullscreen(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	struct compositor_view *view = swc.seat->keyboard->focus.view;
	struct window *window;
	struct screen *screen;

	(void)data, (void)time, (void)value;
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED || !view)
		return;
	while (view->parent && view->parent != view && view->parent->window)
		view = view->parent;
	window = view->window;
	if (!window || window->move.interaction.active || window->resize.interaction.active)
		return;
	if (window->mode == WINDOW_MODE_FULLSCREEN) {
		swc_window_unset_fullscreen(&window->base);
		return;
	}
	// one that cannot change its size would not fill the screen
	if ((window->base.max_width && window->base.max_width <= window->base.min_width) ||
	    (window->base.max_height && window->base.max_height <= window->base.min_height))
		return;
	if ((screen = window_screen(window)))
		swc_window_set_fullscreen(&window->base, &screen->base);
}

static void
handle_screenshot(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	(void)time, (void)value;
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED)
		notify_post(data);
}

// volume, brightness and the like, the menu bar does them. A held key goes on
static const struct {
	uint32_t keysym;
	const char *name;
	bool repeats;
} media_keys[] = {
	{ XKB_KEY_XF86AudioRaiseVolume, "org.puredarwin.key.volume-up", true },
	{ XKB_KEY_XF86AudioLowerVolume, "org.puredarwin.key.volume-down", true },
	{ XKB_KEY_XF86AudioMute, "org.puredarwin.key.mute", false },
	{ XKB_KEY_XF86AudioMicMute, "org.puredarwin.key.mic-mute", false },
	{ XKB_KEY_XF86MonBrightnessUp, "org.puredarwin.key.brightness-up", true },
	{ XKB_KEY_XF86MonBrightnessDown, "org.puredarwin.key.brightness-down", true },
	{ XKB_KEY_XF86KbdBrightnessUp, "org.puredarwin.key.keyboard-light-up", true },
	{ XKB_KEY_XF86KbdBrightnessDown, "org.puredarwin.key.keyboard-light-down", true },
	{ XKB_KEY_XF86KbdLightOnOff, "org.puredarwin.key.keyboard-light-toggle", false },
};
static struct wl_event_source *media_timer;
static const char *media_held;

static int
handle_media_repeat(void *data)
{
	(void)data;
	if (media_held) {
		notify_post(media_held);
		wl_event_source_timer_update(media_timer, 70);
	}
	return 0;
}

static void
handle_media_key(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	size_t i = (size_t)(uintptr_t)data;

	(void)time, (void)value;
	if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		notify_post(media_keys[i].name);
		media_held = media_keys[i].repeats ? media_keys[i].name : NULL;
	} else if (media_held == media_keys[i].name) {
		media_held = NULL;
	}
	if (media_timer)
		wl_event_source_timer_update(media_timer, media_held ? 400 : 0);
}
#endif

static void
handle_switch_vt(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	uint8_t vt = value - XKB_KEY_XF86Switch_VT_1 + 1;

	if (state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		launch_activate_vt(vt);
	}
}

static void
handle_swc_event(struct wl_listener *listener, void *data)
{
	struct event *event = data;

	switch (event->type) {
	case SWC_EVENT_ACTIVATED:
		schedule_updates(-1);
		break;
	case SWC_EVENT_DEACTIVATED:
		compositor.scheduled_updates = 0;
		break;
	}
}

static void
create_surface(struct wl_client *client, struct wl_resource *resource,
               uint32_t id)
{
	struct surface *surface;

	/* Initialize surface. */
	surface = surface_new(client, wl_resource_get_version(resource), id);

	if (!surface) {
		wl_resource_post_no_memory(resource);
		return;
	}

	wl_signal_emit(&swc_compositor.signal.new_surface, surface);
}

static void
create_region(struct wl_client *client, struct wl_resource *resource,
              uint32_t id)
{
	if (!region_new(client, wl_resource_get_version(resource), id)) {
		wl_resource_post_no_memory(resource);
	}
}

static const struct wl_compositor_interface compositor_impl = {
    .create_surface = create_surface,
    .create_region = create_region,
};

static void
bind_compositor(struct wl_client *client, void *data, uint32_t version,
                uint32_t id)
{
	struct wl_resource *resource;

	resource =
	    wl_resource_create(client, &wl_compositor_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &compositor_impl, NULL, NULL);
}

bool
compositor_initialize(void)
{
	struct screen *screen;
	uint32_t keysym;

	compositor.global = wl_global_create(swc.display, &wl_compositor_interface,
	                                     4, NULL, &bind_compositor);

	if (!compositor.global) {
		return false;
	}

	compositor.scheduled_updates = 0;
	compositor.pending_flips = 0;
	compositor.updating = false;
	compositor.damage_all_after_update = false;
	compositor.zoom = 1.0f;
	if (!decor_initialize()) {
		return false;
	}
	pixman_region32_init(&compositor.damage);
	pixman_region32_init(&compositor.opaque);
	wl_list_init(&compositor.views);
	wl_signal_init(&swc_compositor.signal.new_surface);
	compositor.swc_listener.notify = &handle_swc_event;
	wl_signal_add(&swc.event_signal, &compositor.swc_listener);

	wl_list_for_each(screen, &swc.screens, link) target_new(screen);
	if (swc.active) {
		schedule_updates(-1);
	}

	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_CTRL | SWC_MOD_ALT,
	                XKB_KEY_BackSpace, &handle_terminate, NULL);

	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_LOGO, XKB_KEY_space, &handle_lookout, NULL);
#ifdef __linux__
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_LOGO, XKB_KEY_l, &handle_lock, NULL);
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_ANY, XKB_KEY_XF86ScreenSaver, &handle_lock, NULL);
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_CTRL | SWC_MOD_ALT, XKB_KEY_Delete, &handle_force_quit, NULL);
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_LOGO | SWC_MOD_ALT, XKB_KEY_Escape, &handle_force_quit, NULL);
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_CTRL, XKB_KEY_Escape, &handle_monitor, NULL);
	swc_add_binding(SWC_BINDING_KEY, 0, XKB_KEY_F11, &handle_fullscreen, NULL);
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_LOGO | SWC_MOD_SHIFT, XKB_KEY_3, &handle_screenshot, "org.argonix.screenshot.screen");
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_LOGO | SWC_MOD_SHIFT, XKB_KEY_4, &handle_screenshot, "org.argonix.screenshot.selection");
	// Laptop snipping keys can send Super+Shift+S or a dedicated screenshot keysym.
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_LOGO | SWC_MOD_SHIFT, XKB_KEY_s, &handle_screenshot, "org.argonix.screenshot.selection");
	swc_add_binding(SWC_BINDING_KEY, 0, XKB_KEY_XF86SelectiveScreenshot, &handle_screenshot, "org.argonix.screenshot.selection");
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_LOGO | SWC_MOD_SHIFT, XKB_KEY_5, &handle_screenshot, "org.argonix.screenshot.bar");
	// the choice of what, and whether to save or copy it
	swc_add_binding(SWC_BINDING_KEY, 0, XKB_KEY_Print, &handle_screenshot, "org.argonix.screenshot.bar");
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_SHIFT, XKB_KEY_Print, &handle_screenshot, "org.argonix.screenshot.selection");
	media_timer = wl_event_loop_add_timer(swc.event_loop, &handle_media_repeat, NULL);
	for (size_t i = 0; i < sizeof(media_keys) / sizeof(*media_keys); i++)
		swc_add_binding(SWC_BINDING_KEY, SWC_MOD_ANY, media_keys[i].keysym, &handle_media_key, (void *)(uintptr_t)i);
#endif

	for (keysym = XKB_KEY_XF86Switch_VT_1; keysym <= XKB_KEY_XF86Switch_VT_12;
	     ++keysym) {
		swc_add_binding(SWC_BINDING_KEY, SWC_MOD_ANY, keysym, &handle_switch_vt,
		                NULL);
	}

	window_snap_initialize();
	watch_window_style();
	compositor.initialized = true;

	return true;
}

void
compositor_finalize(void)
{
	compositor.initialized = false;

	decor_finalize();
	pixman_region32_fini(&compositor.damage);
	pixman_region32_fini(&compositor.opaque);
	wl_global_destroy(compositor.global);
}

struct wld_buffer *
compositor_get_buffer(struct screen *screen)
{
	struct target *target = target_get(screen);
	if (!target) {
		return NULL;
	}
	// the newest frame, on its way to the display or there already
	return target->next_buffer ? target->next_buffer : target->current_buffer;
}

struct wld_buffer *
compositor_render_to_shm(struct screen *screen)
{
	uint32_t width = screen->base.geometry.width;
	uint32_t height = screen->base.geometry.height;
	struct wld_buffer *buffer;
	struct compositor_view *view;
	pixman_region32_t region;
	pixman_region32_t damage;
	uint32_t caps;

	/* create shm buf */
	buffer = wld_create_buffer(swc.shm->context, width, height,
	                           WLD_FORMAT_ARGB8888, WLD_FLAG_MAP);
	if (!buffer) {
		return NULL;
	}

	caps = wld_capabilities(swc.shm->renderer, buffer);
	if (!(caps & WLD_CAPABILITY_WRITE) ||
	    !wld_set_target_buffer(swc.shm->renderer, buffer)) {
		wld_buffer_unreference(buffer);
		return NULL;
	}

	/* set region */
	pixman_region32_init_rect(&region, 0, 0, width, height);
	pixman_region32_init_rect(&damage, screen->base.geometry.x,
	                          screen->base.geometry.y, width, height);

	/* background */
	wld_fill_region(swc.shm->renderer, DEFAULT_BG, &region);

	wl_list_for_each_reverse(view, &compositor.views, link)
	{
		struct wld_buffer *src = view->buffer;

		if (!view->visible || !session_lock_allows(view)) {
			continue;
		}

		if (src &&
		    !(wld_capabilities(swc.shm->renderer, src) & WLD_CAPABILITY_READ)) {
			src = view->base.buffer;
		}

		if (src &&
		    (wld_capabilities(swc.shm->renderer, src) & WLD_CAPABILITY_READ)) {
			const struct swc_rectangle *geom = &view->base.geometry;
			int32_t src_x = view->window ? view->buffer_offset_x : 0;
			int32_t src_y = view->window ? view->buffer_offset_y : 0;
			int32_t dst_x = geom->x - src_x - screen->base.geometry.x;
			int32_t dst_y = geom->y - src_y - screen->base.geometry.y;
			pixman_region32_t source_region;

			pixman_region32_init_rect(&source_region, src_x, src_y, geom->width,
			                          geom->height);
			pixman_region32_intersect_rect(&source_region, &source_region, 0, 0,
			                               view->content_width, view->content_height);
			wld_set_source(swc.shm->renderer, &view->source);
			if (wld_format_has_alpha(src->format)) {
				wld_blend_region(swc.shm->renderer, src, dst_x, dst_y,
				                 &source_region);
			} else {
				wld_copy_region(swc.shm->renderer, src, dst_x, dst_y,
				                &source_region);
			}
			wld_set_source(swc.shm->renderer, NULL);
			pixman_region32_fini(&source_region);
		}

		if ((view->border.outwidth > 0 || view->border.inwidth > 0) &&
		    view->base.buffer) {
			pixman_region32_t view_region, view_damage, border_damage;
			const struct swc_rectangle *geom = &view->base.geometry;
			const struct swc_rectangle *target_geom = &screen->base.geometry;

			pixman_region32_init_rect(&view_region, geom->x, geom->y,
			                          geom->width, geom->height);
			pixman_region32_init_with_extents(&view_damage, &view->extents);
			pixman_region32_init(&border_damage);

			pixman_region32_intersect(&view_damage, &view_damage, &damage);
			pixman_region32_subtract(&view_damage, &view_damage, &view->clip);
			pixman_region32_subtract(&border_damage, &view_damage,
			                         &view_region);

			pixman_region32_t in_rect;
			pixman_region32_init_rect(&in_rect,
			                          geom->x - view->border.inwidth,
			                          geom->y - view->border.inwidth,
			                          geom->width + (2 * view->border.inwidth),
			                          geom->height +
			                              (2 * view->border.inwidth));

			pixman_region32_t out_border;
			pixman_region32_init(&out_border);
			pixman_region32_subtract(&out_border, &border_damage, &in_rect);

			pixman_region32_t in_border;
			pixman_region32_init(&in_border);
			pixman_region32_subtract(&in_border, &in_rect, &view_region);
			pixman_region32_intersect(&in_border, &in_border, &border_damage);

			if (view->border.outwidth > 0 &&
			    pixman_region32_not_empty(&out_border)) {
				pixman_region32_translate(&out_border, -target_geom->x,
				                          -target_geom->y);
				wld_fill_region(swc.shm->renderer, view->border.outcolor,
				                &out_border);
			}

			if (view->border.inwidth > 0 &&
			    pixman_region32_not_empty(&in_border)) {
				pixman_region32_translate(&in_border, -target_geom->x,
				                          -target_geom->y);
				wld_fill_region(swc.shm->renderer, view->border.incolor,
				                &in_border);
			}

			pixman_region32_fini(&border_damage);
			pixman_region32_fini(&view_region);
			pixman_region32_fini(&view_damage);
			pixman_region32_fini(&in_rect);
			pixman_region32_fini(&out_border);
			pixman_region32_fini(&in_border);
		}

		if (view->decor.top || view->decor.right || view->decor.bottom ||
		    view->decor.left) {
			const struct swc_rectangle *target_geom = &screen->base.geometry;
			decor_repaint(swc.shm->renderer, target_geom, view, &damage);
		}
	}

	draw_overlays(swc.shm->renderer, &screen->base.geometry);

	wld_flush(swc.shm->renderer);
	pixman_region32_fini(&region);
	pixman_region32_fini(&damage);

	return buffer;
}
