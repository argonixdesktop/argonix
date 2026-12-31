/* swc: surface.c
 *
 * Copyright (c) 2013-2020 Michael Forney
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

#include "surface.h"
#include "android.h"
#include "compositor.h"
#include "event.h"
#include "internal.h"
#include "output.h"
#include "region.h"
#include "screen.h"
#include "fractional_scale.h"
#include "pd_decoration.h"
#include "subsurface.h"
#include "util.h"
#include "view.h"
#include "wayland_buffer.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <wld/wld.h>

/**
 * Removes a buffer from a surface state.
 */
static void
handle_buffer_destroy(struct wl_listener *listener, void *data)
{
	struct surface_state *state;

	state = wl_container_of(listener, state, buffer_destroy_listener);
	state->buffer = NULL;
	state->buffer_resource = NULL;
}

static void
handle_role_destroy(struct wl_listener *listener, void *data)
{
	struct surface *surface = wl_container_of(listener, surface, role_destroy_listener);

	(void)data;

	surface->role = NULL;
}

static void
state_initialize(struct surface_state *state)
{
	state->buffer = NULL;
	/*layer-shell rejects surfaces with a pre-existing buffer */
	state->buffer_resource = NULL;
	state->buffer_destroy_listener.notify = &handle_buffer_destroy;

	pixman_region32_init(&state->damage);
	pixman_region32_init(&state->opaque);
	pixman_region32_init_with_extents(&state->input, &infinite_extents);
	pixman_region32_init(&state->blur);
	state->blur_radius = 0;
	state->scale = (struct surface_scale){ .buffer = 1 };

	wl_list_init(&state->frame_callbacks);
	wl_list_init(&state->subsurfaces_below);
	wl_list_init(&state->subsurfaces_above);
}

static void
state_finalize(struct surface_state *state)
{
	struct wl_resource *resource, *tmp;

	if (state->buffer) {
		wl_list_remove(&state->buffer_destroy_listener.link);
	}

	pixman_region32_fini(&state->damage);
	pixman_region32_fini(&state->opaque);
	pixman_region32_fini(&state->input);
	pixman_region32_fini(&state->blur);

	/* Remove all leftover callbacks. */
	wl_list_for_each_safe(resource, tmp, &state->frame_callbacks, link)
	    wl_resource_destroy(resource);
}

/**
 * In order to set the buffer of a surface state (current or pending), we need
 * to manage the destroy listeners we have for the new and old buffer.
 */
static void
state_set_buffer(struct surface_state *state, struct wl_resource *resource)
{
	struct wld_buffer *buffer = resource ? wayland_buffer_get(resource) : NULL;

	if (state->buffer) {
		wl_list_remove(&state->buffer_destroy_listener.link);
	}

	if (buffer) {
		wl_resource_add_destroy_listener(resource,
		                                 &state->buffer_destroy_listener);
	}

	state->buffer = buffer;
	// only what can be drawn is kept: nothing would tell when another one is gone
	state->buffer_resource = buffer ? resource : NULL;
}

static void
handle_frame(struct view_handler *handler, uint32_t time)
{
	struct surface *surface = wl_container_of(handler, surface, view_handler);
	struct wl_resource *resource, *tmp;

	wl_list_for_each_safe(resource, tmp, &surface->state.frame_callbacks, link)
	{
		wl_callback_send_done(resource, time);
		wl_resource_destroy(resource);
	}

	wl_list_init(&surface->state.frame_callbacks);
}

static void
handle_screens(struct view_handler *handler, uint32_t entered, uint32_t left)
{
	struct surface *surface = wl_container_of(handler, surface, view_handler);
	struct screen *screen;
	struct output *output;
	struct wl_client *client;
	struct wl_resource *resource;

	client = wl_resource_get_client(surface->resource);

	wl_list_for_each(screen, &swc.screens, link)
	{
		if (!((entered | left) & screen_mask(screen))) {
			continue;
		}

		wl_list_for_each(output, &screen->outputs, link)
		{
			resource = wl_resource_find_for_client(&output->resources, client);

			if (resource) {
				if (entered & screen_mask(screen)) {
					wl_surface_send_enter(surface->resource, resource);
				} else if (left & screen_mask(screen)) {
					wl_surface_send_leave(surface->resource, resource);
				}
			}
		}
	}
	fractional_scale_update(surface);
	pd_decoration_surface_scaled(surface);
}

static const struct view_handler_impl view_handler_impl = {
    .frame = handle_frame,
    .screens = handle_screens,
};

static void
attach(struct wl_client *client, struct wl_resource *resource,
       struct wl_resource *buffer_resource, int32_t x, int32_t y)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	surface->pending.commit |= SURFACE_COMMIT_ATTACH;
	surface->next.attached = true;

	state_set_buffer(&surface->pending.state, buffer_resource);
	surface->pending.x = x;
	surface->pending.y = y;
}

static void
damage(struct wl_client *client, struct wl_resource *resource, int32_t x,
       int32_t y, int32_t width, int32_t height)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	surface->pending.commit |= SURFACE_COMMIT_DAMAGE;
	pixman_region32_union_rect(&surface->pending.state.damage,
	                           &surface->pending.state.damage, x, y, width,
	                           height);
}

static void
frame(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct surface *surface = wl_resource_get_user_data(resource);
	struct wl_resource *callback_resource;

	callback_resource =
	    wl_resource_create(client, &wl_callback_interface, 1, id);
	if (!callback_resource) {
		wl_resource_post_no_memory(resource);
		return;
	}
	surface->pending.commit |= SURFACE_COMMIT_FRAME;
	wl_resource_set_implementation(callback_resource, NULL, NULL,
	                               &remove_resource);
	wl_list_insert(surface->pending.state.frame_callbacks.prev,
	               wl_resource_get_link(callback_resource));
}

static void
set_opaque_region(struct wl_client *client, struct wl_resource *resource,
                  struct wl_resource *region_resource)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	surface->pending.commit |= SURFACE_COMMIT_OPAQUE;

	if (region_resource) {
		pixman_region32_t *region = wl_resource_get_user_data(region_resource);
		pixman_region32_copy(&surface->pending.state.opaque, region);
	} else {
		pixman_region32_clear(&surface->pending.state.opaque);
	}
}

static void
set_input_region(struct wl_client *client, struct wl_resource *resource,
                 struct wl_resource *region_resource)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	surface->pending.commit |= SURFACE_COMMIT_INPUT;

	if (region_resource) {
		pixman_region32_t *region = wl_resource_get_user_data(region_resource);
		pixman_region32_copy(&surface->pending.state.input, region);
	} else {
		pixman_region32_reset(&surface->pending.state.input, &infinite_extents);
	}
}

static inline void
trim_region(pixman_region32_t *region, uint32_t width, uint32_t height)
{
	pixman_region32_intersect_rect(region, region, 0, 0, width, height);
}

void
surface_content(struct surface *surface, uint32_t *width, uint32_t *height, struct wld_source *source)
{
	const struct surface_scale *s = &surface->state.scale;
	struct wld_buffer *buffer = surface->state.buffer;
	float w, h;

	*width = *height = 0;
	*source = (struct wld_source){ 0, 0, 1, 1 };
	if (!buffer)
		return;
	w = s->width > 0 ? s->width : (float)buffer->width / s->buffer;
	h = s->width > 0 ? s->height : (float)buffer->height / s->buffer;
	*width = s->to_width > 0 ? (uint32_t)s->to_width : (uint32_t)MAX(ceilf(w), 1);
	*height = s->to_width > 0 ? (uint32_t)s->to_height : (uint32_t)MAX(ceilf(h), 1);
	source->x = s->width > 0 ? s->x * s->buffer : 0;
	source->y = s->width > 0 ? s->y * s->buffer : 0;
	source->sx = w * s->buffer / *width;
	source->sy = h * s->buffer / *height;
}

// damage a client gave in its buffer's pixels, in the surface's units
static void
add_buffer_damage(pixman_region32_t *damage, pixman_region32_t *pixels, const struct wld_source *source)
{
	int count;
	pixman_box32_t *b = pixman_region32_rectangles(pixels, &count);

	if (source->x == 0 && source->y == 0 && source->sx == 1 && source->sy == 1) {
		pixman_region32_union(damage, damage, pixels);
		return;
	}
	for (int i = 0; i < count; i++) {
		// a client may damage as much as an int holds
		float limit = 1 << 24;
		int32_t x1 = (int32_t)floorf((MAX(b[i].x1, 0) - source->x) / source->sx), y1 = (int32_t)floorf((MAX(b[i].y1, 0) - source->y) / source->sy);
		int32_t x2 = (int32_t)ceilf(MIN((b[i].x2 - source->x) / source->sx, limit)), y2 = (int32_t)ceilf(MIN((b[i].y2 - source->y) / source->sy, limit));

		if (x2 > x1 && y2 > y1)
			pixman_region32_union_rect(damage, damage, x1, y1, (uint32_t)(x2 - x1), (uint32_t)(y2 - y1));
	}
}

static void
surface_apply(struct surface *surface, struct surface_pending *pending)
{
	struct wld_buffer *buffer;
	struct wld_source source;
	uint32_t width, height;
	bool rescaled = false, recut = false;

	if (pending->commit & SURFACE_COMMIT_SCALE) {
		rescaled = memcmp(&surface->state.scale, &pending->state.scale, sizeof(surface->state.scale)) != 0;
		surface->state.scale = pending->state.scale;
	}

	/* Attach */
	if (pending->commit & SURFACE_COMMIT_ATTACH) {
		if (surface->state.buffer &&
		    surface->state.buffer != pending->state.buffer) {
#ifdef ENABLE_DRM
			if (!surface->state.release.timeline)
				compositor_finish_reading(surface->state.buffer);
#endif
			wl_buffer_send_release(surface->state.buffer_resource);
		}

		// drawn from until now, also when the same buffer comes again
		sync_point_release(&surface->state.release, true);
		sync_point_move(&surface->state.release, &pending->state.release);
		sync_point_clear(&pending->acquire);

		state_set_buffer(&surface->state,
		                 pending->state.buffer_resource);
	}

	buffer = surface->state.buffer;
	surface_content(surface, &width, &height, &source);
	if (rescaled)
		pixman_region32_union_rect(&surface->state.damage, &surface->state.damage, 0, 0, width, height);

	/* Damage */
	if (pending->commit & SURFACE_COMMIT_DAMAGE) {
		pixman_region32_union(&surface->state.damage, &surface->state.damage,
		                      &pending->state.damage);
		pixman_region32_clear(&pending->state.damage);
		add_buffer_damage(&surface->state.damage, &pending->buffer_damage, &source);
		pixman_region32_clear(&pending->buffer_damage);
	}

	/* Opaque */
	if (pending->commit & SURFACE_COMMIT_OPAQUE) {
		pixman_region32_copy(&surface->state.opaque,
		                     &pending->state.opaque);
	}

	/* Input */
	if (pending->commit & SURFACE_COMMIT_INPUT) {
		pixman_region32_copy(&surface->state.input,
		                     &pending->state.input);
		if (surface->cut)
			recut = android_cut(surface);
	}

	if (pending->commit & SURFACE_COMMIT_BLUR_RADIUS) {
		surface->state.blur_radius = pending->state.blur_radius;
		pixman_region32_union(&surface->state.damage, &surface->state.damage, &surface->state.blur);
	}

	// blur, damaged whole so the blurred background is redrawn with the new shape
	if (pending->commit & SURFACE_COMMIT_BLUR) {
		pixman_region32_union(&surface->state.damage, &surface->state.damage, &surface->state.blur);
		pixman_region32_copy(&surface->state.blur, &pending->state.blur);
		pixman_region32_union(&surface->state.damage, &surface->state.damage, &surface->state.blur);
	}

	if (pending->commit & SURFACE_COMMIT_ALPHA && surface->state.faded != pending->state.faded) {
		surface->state.faded = pending->state.faded;
		pixman_region32_union_rect(&surface->state.damage, &surface->state.damage, 0, 0, width, height);
	}

	if (pending->commit & SURFACE_COMMIT_TEARING)
		surface->state.tearing = pending->state.tearing;

	/* Frame */
	if (pending->commit & SURFACE_COMMIT_FRAME) {
		wl_list_insert_list(&surface->state.frame_callbacks,
		                    &pending->state.frame_callbacks);
		wl_list_init(&pending->state.frame_callbacks);
	}

	trim_region(&surface->state.damage, width, height);
	trim_region(&surface->state.opaque, width, height);

	if (surface->view) {
		// clear all over it is no window yet
		if (pending->commit & SURFACE_COMMIT_ATTACH || rescaled || recut) {
			view_attach(surface->view, surface->cut && !surface->has_window_geometry ? NULL : buffer);
		}
#ifdef ENABLE_DRM
		compositor_prepare_view(surface->view);
#endif
		view_update(surface->view);
	}

	pending->commit = 0;

	if (surface->subsurface) {
		surface->subsurface->pending = false;
	}

	if (surface->subsurface) {
		subsurface_update_visibility(surface->subsurface);
	}

	subsurface_parent_commit(surface);
	wl_signal_emit(&surface->signal.commit, surface);

	struct subsurface *child;
	wl_list_for_each(child, &surface->subsurfaces, link)
	{
		if (!child->pending || !subsurface_is_synchronized(child)) {
			continue;
		}
		if (child->surface) {
			surface_commit_pending(child->surface);
		}
	}
}

struct waiting_commit {
	struct surface *surface;
	struct surface_pending pending;
	// tells when the buffer is drawn, only of the oldest
	struct wl_event_source *source;
	struct wl_list link;
};

static void
waiting_commit_free(struct waiting_commit *waiting)
{
	if (waiting->source)
		wl_event_source_remove(waiting->source);
	wl_list_remove(&waiting->link);
	sync_point_release(&waiting->pending.state.release, false);
	sync_point_clear(&waiting->pending.acquire);
	state_finalize(&waiting->pending.state);
	pixman_region32_fini(&waiting->pending.buffer_damage);
	free(waiting);
}

static int
handle_drawn(int fd, uint32_t mask, void *data);

// applies the commits that are ready, in their order, and waits for the first that is not
static void
apply_waiting(struct surface *surface)
{
	struct waiting_commit *waiting, *next;

	wl_list_for_each_safe(waiting, next, &surface->waiting, link)
	{
		if (!sync_point_reached(&waiting->pending.acquire)) {
			int fd = waiting->source ? -1 : sync_point_eventfd(&waiting->pending.acquire);

			if (fd >= 0) {
				waiting->source = wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE, handle_drawn, waiting);
				// the loop has a descriptor of its own
				close(fd);
			}
			if (waiting->source)
				return;
		}
		surface_apply(surface, &waiting->pending);
		waiting_commit_free(waiting);
	}
}

static int
handle_drawn(int fd, uint32_t mask, void *data)
{
	struct waiting_commit *waiting = data;

	(void)fd, (void)mask;
	wl_event_source_remove(waiting->source);
	waiting->source = NULL;
	apply_waiting(waiting->surface);
	return 0;
}

// takes the pending state out of the surface, which goes on with an empty one
static bool
wait_with_pending(struct surface *surface)
{
	struct waiting_commit *waiting = calloc(1, sizeof(*waiting));
	struct surface_pending *from = &surface->pending, *to;

	if (!waiting)
		return false;
	to = &waiting->pending;
	waiting->surface = surface;
	state_initialize(&to->state);
	pixman_region32_init(&to->buffer_damage);
	to->commit = from->commit;
	to->x = from->x, to->y = from->y;
	if (from->commit & SURFACE_COMMIT_ATTACH)
		state_set_buffer(&to->state, from->state.buffer_resource);
	pixman_region32_copy(&to->state.damage, &from->state.damage);
	pixman_region32_clear(&from->state.damage);
	pixman_region32_copy(&to->buffer_damage, &from->buffer_damage);
	pixman_region32_clear(&from->buffer_damage);
	pixman_region32_copy(&to->state.opaque, &from->state.opaque);
	pixman_region32_copy(&to->state.input, &from->state.input);
	pixman_region32_copy(&to->state.blur, &from->state.blur);
	to->state.blur_radius = from->state.blur_radius;
	to->state.scale = from->state.scale;
	to->state.tearing = from->state.tearing;
	to->state.faded = from->state.faded;
	wl_list_insert_list(&to->state.frame_callbacks, &from->state.frame_callbacks);
	wl_list_init(&from->state.frame_callbacks);
	sync_point_move(&to->acquire, &from->acquire);
	sync_point_move(&to->state.release, &from->state.release);
	from->commit = 0;
	wl_list_insert(surface->waiting.prev, &waiting->link);
	return true;
}

void
surface_commit_pending(struct surface *surface)
{
	if (!wl_list_empty(&surface->waiting) || !sync_point_reached(&surface->pending.acquire)) {
		if (wait_with_pending(surface)) {
			if (surface->subsurface)
				surface->subsurface->pending = false;
			apply_waiting(surface);
			return;
		}
	}
	surface_apply(surface, &surface->pending);
}

static void
commit(struct wl_client *client, struct wl_resource *resource)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	if (!syncobj_check_commit(surface))
		return;
	if (surface->next.attached) {
		// a buffer the parent's commit never came for was not shown
		sync_point_release(&surface->pending.state.release, false);
		sync_point_move(&surface->pending.acquire, &surface->next.acquire);
		sync_point_move(&surface->pending.state.release, &surface->next.release);
		surface->next.attached = false;
	}

	if (surface->subsurface &&
	    subsurface_is_synchronized(surface->subsurface)) {
		surface->subsurface->pending = true;
		return;
	}

	surface_commit_pending(surface);
}

static void
set_buffer_transform(struct wl_client *client, struct wl_resource *surface,
                     int32_t transform)
{
	if (transform != WL_OUTPUT_TRANSFORM_NORMAL) {
		wl_resource_post_error(surface, WL_SURFACE_ERROR_INVALID_TRANSFORM,
		                       "buffer transform %" PRId32 " not supported",
		                       transform);
	}
}

static void
set_buffer_scale(struct wl_client *client, struct wl_resource *resource,
                 int32_t scale)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	if (scale < 1) {
		wl_resource_post_error(resource, WL_SURFACE_ERROR_INVALID_SCALE,
		                       "buffer scale %" PRId32 " is not positive", scale);
		return;
	}
	surface->pending.state.scale.buffer = scale;
	surface->pending.commit |= SURFACE_COMMIT_SCALE;
}

static void
damage_buffer(struct wl_client *client, struct wl_resource *resource, int32_t x,
              int32_t y, int32_t w, int32_t h)
{
	struct surface *surface = wl_resource_get_user_data(resource);

	surface->pending.commit |= SURFACE_COMMIT_DAMAGE;
	pixman_region32_union_rect(&surface->pending.buffer_damage, &surface->pending.buffer_damage, x, y, w, h);
}

static const struct wl_surface_interface surface_impl = {
    .destroy = destroy_resource,
    .attach = attach,
    .damage = damage,
    .frame = frame,
    .set_opaque_region = set_opaque_region,
    .set_input_region = set_input_region,
    .commit = commit,
    .set_buffer_transform = set_buffer_transform,
    .set_buffer_scale = set_buffer_scale,
    .damage_buffer = damage_buffer,
};

static void
surface_destroy(struct wl_resource *resource)
{
	struct surface *surface = wl_resource_get_user_data(resource);
	struct waiting_commit *waiting, *next;

	// a client such as Xwayland keeps a buffer, and its descriptor here, until it hears of the release
	if (surface->state.buffer) {
#ifdef ENABLE_DRM
		if (!surface->state.release.timeline)
			compositor_finish_reading(surface->state.buffer);
#endif
		wl_buffer_send_release(surface->state.buffer_resource);
	}
	wl_list_for_each_safe(waiting, next, &surface->waiting, link)
		waiting_commit_free(waiting);
	sync_point_release(&surface->state.release, true);
	sync_point_release(&surface->pending.state.release, false);
	sync_point_clear(&surface->pending.acquire);
	sync_point_clear(&surface->next.acquire);
	sync_point_clear(&surface->next.release);
	state_finalize(&surface->state);
	state_finalize(&surface->pending.state);
	pixman_region32_fini(&surface->pending.buffer_damage);

	if (surface->view) {
		wl_list_remove(&surface->view_handler.link);
	}
	if (surface->role) {
		wl_list_remove(&surface->role_destroy_listener.link);
	}

	free(surface);
}

/**
 * Construct a new surface, adding it to the given client as id.
 *
 * The surface will be free'd automatically when its resource is destroyed.
 *
 * @return The newly allocated surface.
 */
struct surface *
surface_new(struct wl_client *client, uint32_t version, uint32_t id)
{
	struct surface *surface;

	surface = calloc(1, sizeof(*surface));
	if (!surface) {
		goto error0;
	}

	surface->resource =
	    wl_resource_create(client, &wl_surface_interface, version, id);
	if (!surface->resource) {
		goto error1;
	}
	wl_resource_set_implementation(surface->resource, &surface_impl, surface,
	                               &surface_destroy);

	/* Initialize the surface. */
	surface->pending.commit = 0;
	wl_list_init(&surface->waiting);
	wl_signal_init(&surface->signal.commit);
	surface->view = NULL;
	surface->view_handler.impl = &view_handler_impl;
	surface->role = NULL;
	surface->role_destroy_listener.notify = handle_role_destroy;
	surface->subsurface = NULL;
	wl_list_init(&surface->subsurfaces);
	surface->has_window_geometry = false;
	surface->window_x = 0;
	surface->window_y = 0;
	surface->window_width = 0;
	surface->window_height = 0;
	surface->window_geometry_applied = false;

	state_initialize(&surface->state);
	state_initialize(&surface->pending.state);
	pixman_region32_init(&surface->pending.buffer_damage);

	return surface;

error1:
	free(surface);
error0:
	return NULL;
}

void
surface_set_view(struct surface *surface, struct view *view)
{
	if (surface->view == view) {
		return;
	}

	if (surface->view) {
		wl_list_remove(&surface->view_handler.link);
	}

	surface->view = view;

	if (view) {
		wl_list_insert(&view->handlers, &surface->view_handler.link);
		view_attach(view, surface->state.buffer);
		view_update(view);
	}
}

bool
surface_set_role(struct surface *surface, struct wl_resource *role)
{
	if (surface->role) {
		return false;
	}

	surface->role = role;
	wl_resource_add_destroy_listener(role, &surface->role_destroy_listener);
	return true;
}

bool
surface_has_buffer(struct surface *surface)
{
	return surface->state.buffer_resource ||
	       ((surface->pending.commit & SURFACE_COMMIT_ATTACH) &&
	        surface->pending.state.buffer_resource);
}
