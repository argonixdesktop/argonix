/* swc: libswc/screen.c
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

#include "screen.h"
#include "window_position.h"
#ifdef ENABLE_DRM
#include "drm.h"
#else
#include "fb.h"
#endif
#include "event.h"
#include "internal.h"
#ifdef ENABLE_DRM
#include "mouse.h"
#endif
#include "mode.h"
#include "output.h"
#ifdef ENABLE_DRM
#include "plane.h"
#endif
#include "pointer.h"
#include "seat.h"
#include "util.h"
#include <pixman.h>
#include "view.h"
#include "output_management.h"
#include "layer_shell.h"
#include "session_lock.h"
#include "compositor.h"
#include "fractional_scale.h"
#ifdef ENABLE_XWAYLAND
#include "xwm.h"
#endif

#include "swc-server-protocol.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wld/wld.h>

#define INTERNAL(s) ((struct screen *)(s))

static struct screen *active_screen;
static const struct swc_screen_handler null_handler;

static bool
handle_motion(struct pointer_handler *handler,
              uint32_t time,
              wl_fixed_t x,
              wl_fixed_t y);

struct pointer_handler screens_pointer_handler = {
    .motion = handle_motion,
};

EXPORT void
swc_screen_set_handler(struct swc_screen *base,
                       const struct swc_screen_handler *handler,
                       void *data)
{
	struct screen *screen = INTERNAL(base);

	screen->handler = handler;
	screen->handler_data = data;
}

bool
screens_initialize(void)
{
	wl_list_init(&swc.screens);

	if (!
#ifdef ENABLE_DRM
	    drm_create_screens(&swc.screens)
#else
	    fb_create_screens(&swc.screens)
#endif
	) {
		return false;
	}

	if (wl_list_empty(&swc.screens)) {
		return false;
	}

	return true;
}

void
screens_finalize(void)
{
	struct screen *screen, *tmp;

	wl_list_for_each_safe(screen, tmp, &swc.screens, link)
	    screen_destroy(screen);
}

static void
bind_screen(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct screen *screen = data;
	struct wl_resource *resource;

	resource = wl_resource_create(client, &swc_screen_interface, version, id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}

	wl_resource_set_implementation(resource, NULL, screen, screen ? &remove_resource : NULL);
	if (screen)
		wl_list_insert(&screen->resources, wl_resource_get_link(resource));
}

void
screen_pixels(struct screen *screen, uint32_t *width, uint32_t *height)
{
	const struct mode *mode = &screen->planes.primary.mode;

	*width = screen->transform & 1 ? mode->height : mode->width;
	*height = screen->transform & 1 ? mode->width : mode->height;
}

void
screen_box_to_display(struct screen *screen, pixman_box32_t *box)
{
	uint32_t width, height;

	screen_pixels(screen, &width, &height);
	*box = wld_turn_box((pixman_box32_t){ (int32_t)floorf(box->x1 * screen->scale), (int32_t)floorf(box->y1 * screen->scale),
	                                      (int32_t)ceilf(box->x2 * screen->scale), (int32_t)ceilf(box->y2 * screen->scale) },
	                    screen->transform, (int32_t)width, (int32_t)height);
}

void
screen_point_from_display(struct screen *screen, double *x, double *y)
{
	const struct swc_rectangle *geom = &screen->base.geometry;
	float fx = (float)*x, fy = (float)*y;

	wld_unturn_point(&fx, &fy, screen->transform, 1, 1);
	*x = geom->x + fx * geom->width;
	*y = geom->y + fy * geom->height;
}

struct screen *
screen_built_in(void)
{
	struct screen *screen;
	struct output *output;

	wl_list_for_each(screen, &swc.screens, link)
		wl_list_for_each(output, &screen->outputs, link)
			if (output_built_in(output))
				return screen;
	return wl_container_of(swc.screens.next, screen, link);
}

// the units the display's pixels make, one that is cut at the edge included
static void
size_from_mode(struct screen *screen)
{
	uint32_t width, height;

	screen_pixels(screen, &width, &height);
	width = (uint32_t)ceilf(width / screen->scale - 0.01f);
	height = (uint32_t)ceilf(height / screen->scale - 0.01f);
	view_set_size(&screen->planes.primary.view, width, height);
	screen->base.geometry.width = width;
	screen->base.geometry.height = height;
}

// a scale that makes things about as large as they are meant to be, for a display nobody has set up yet
static float
usual_scale(struct output *output)
{
	const struct mode *mode = output->preferred_mode;
	float dpi, scale;

	// projectors and virtual displays give no size, or only its proportions
	if (!mode || output->physical_width < 100 || output->physical_height < 60)
		return 1;
	dpi = mode->width * 25.4f / output->physical_width;
	// a laptop is looked at from closer
	scale = roundf(dpi / (output_built_in(output) ? 125 : 105) * 4) / 4;
	return scale < 1.25f ? 1 : scale > 3 ? 3 : scale;
}

struct screen *
#ifdef ENABLE_DRM
screen_new(struct drm_card *card, uint32_t crtc, struct output *output, struct plane *cursor_plane)
#else
screen_new(struct output *output)
#endif
{
	struct screen *screen;
	int32_t x = 0;

	/* Simple heuristic for initial screen positioning. */
	wl_list_for_each(screen, &swc.screens, link) x =
	    MAX(x, screen->base.geometry.x + screen->base.geometry.width);

	if (!(screen = calloc(1, sizeof(*screen)))) {
		goto error0;
	}

	screen->global = wl_global_create(
	    swc.display, &swc_screen_interface, 1, screen, &bind_screen);

	if (!screen->global) {
		ERROR("Failed to create screen global\n");
		goto error1;
	}

#ifdef ENABLE_DRM
	screen->card = card;
	screen->crtc = crtc;
	if (!primary_plane_initialize(&screen->planes.primary,
	                              card, crtc,
	                              output->preferred_mode,
	                              &output->connector,
	                              1)) {
		ERROR("Failed to initialize primary plane\n");
		goto error2;
	}

	if (cursor_plane)
		cursor_plane->screen = screen;
	screen->planes.cursor = cursor_plane;
#else
	if (!primary_plane_initialize(&screen->planes.primary,
	                              output->preferred_mode)) {
		ERROR("Failed to initialize primary plane\n");
		goto error2;
	}
	screen->planes.cursor = NULL;
#endif

	screen->handler = &null_handler;
	wl_signal_init(&screen->destroy_signal);
	wl_list_init(&screen->resources);
	wl_list_init(&screen->outputs);
	wl_list_insert(&screen->outputs, &output->link);
	wl_list_init(&screen->modifiers);

	screen->scale = usual_scale(output);
	size_from_mode(screen);
	view_move(&screen->planes.primary.view, x, 0);
	screen->base.geometry = screen->planes.primary.view.geometry;
	screen->base.usable_geometry = screen->base.geometry;

	swc.manager->new_screen(&screen->base);

	return screen;

error2:
	wl_global_destroy(screen->global);
error1:
	free(screen);
error0:
	return NULL;
}

void
screen_destroy(struct screen *screen)
{
	struct output *output, *next;

	if (active_screen == screen) {
		active_screen = NULL;
	}
	if (screen->handler->destroy) {
		screen->handler->destroy(screen->handler_data);
	}
	wl_signal_emit(&screen->destroy_signal, NULL);
	wl_list_for_each_safe(output, next, &screen->outputs, link)
	    output_destroy(output);
	{
		struct wl_resource *resource, *tmp;

		wl_resource_for_each_safe(resource, tmp, &screen->resources) {
			wl_list_remove(wl_resource_get_link(resource));
			wl_list_init(wl_resource_get_link(resource));
			wl_resource_set_user_data(resource, NULL);
		}
	}
	retire_global(screen->global);
	primary_plane_finalize(&screen->planes.primary);
#ifdef ENABLE_DRM
	if (screen->planes.cursor) {
		plane_destroy(screen->planes.cursor);
	}
#endif
	free(screen);
}

void
screen_update_usable_geometry(struct screen *screen)
{
	pixman_region32_t total_usable, usable;
	pixman_box32_t *extents;
	struct screen_modifier *modifier;
	struct swc_rectangle *geom = &screen->base.geometry;

	DEBUG("Updating usable geometry\n");

	pixman_region32_init_rect(
	    &total_usable, geom->x, geom->y, geom->width, geom->height);
	pixman_region32_init(&usable);

	wl_list_for_each(modifier, &screen->modifiers, link)
	{
		modifier->modify(modifier, geom, &usable);
		pixman_region32_intersect(&total_usable, &total_usable, &usable);
	}

	extents = pixman_region32_extents(&total_usable);

	if (extents->x1 != screen->base.usable_geometry.x ||
	    extents->y1 != screen->base.usable_geometry.y ||
	    (extents->x2 - extents->x1) != screen->base.usable_geometry.width ||
	    (extents->y2 - extents->y1) != screen->base.usable_geometry.height) {
		screen->base.usable_geometry.x = extents->x1;
		screen->base.usable_geometry.y = extents->y1;
		screen->base.usable_geometry.width = extents->x2 - extents->x1;
		screen->base.usable_geometry.height = extents->y2 - extents->y1;

		window_position_usable_area_changed();
		if (screen->handler->usable_geometry_changed) {
			screen->handler->usable_geometry_changed(screen->handler_data);
		}
	}
}

// the pointer may go anywhere on any screen, worked out again whenever a screen changes size
void
screens_update_pointer_region(void)
{
	pixman_region32_t region;
	struct screen *screen;

	if (!swc.seat || !swc.seat->pointer)
		return;
	pixman_region32_init(&region);
	wl_list_for_each(screen, &swc.screens, link)
	{
		struct swc_rectangle *geom = &screen->base.geometry;

		pixman_region32_union_rect(&region, &region, geom->x, geom->y, geom->width, geom->height);
	}
	pointer_set_region(swc.seat->pointer, &region);
	pixman_region32_fini(&region);
}

static int
destroy_global(void *data)
{
	wl_global_destroy(data);
	return 0;
}

void
retire_global(struct wl_global *global)
{
	struct wl_event_source *timer = wl_event_loop_add_timer(swc.event_loop, &destroy_global, global);

	wl_global_set_user_data(global, NULL);
	wl_global_remove(global);
	if (timer)
		wl_event_source_timer_update(timer, 5000);
}

#ifdef ENABLE_DRM
// waits until the display has the last frame it was given, whose event points at the screen
static bool
settle(struct screen *screen)
{
	for (int tries = 0; tries < 150; tries++) {
		wl_event_loop_dispatch_idle(swc.event_loop);
		if (!compositor_flip_pending(screen))
			return true;
		drm_wait(10);
	}
	ERROR("display %d does not finish its frame\n", screen->id);
	return false;
}

// sharing part of an edge, or some of their area
static bool
adjoins(const struct swc_rectangle *a, const struct swc_rectangle *b)
{
	int32_t across = MIN(a->x + (int32_t)a->width, b->x + (int32_t)b->width) - MAX(a->x, b->x);
	int32_t down = MIN(a->y + (int32_t)a->height, b->y + (int32_t)b->height) - MAX(a->y, b->y);

	return across >= 0 && down >= 0 && across + down > 0;
}

// where the screens are: as they were placed, with the first, the main one, at 0,0. One that nobody placed, that would
// lie half over another or that the pointer could not reach goes to the right of the others
static void
arrange(struct swc_rectangle *at)
{
	struct screen *screen, *main = wl_container_of(swc.screens.next, main, link), *other;
	int32_t origin_x = main->placed ? main->place_x : 0, origin_y = main->placed ? main->place_y : 0, right;
	uint32_t settled = screen_mask(main);
	bool more = true;

	wl_list_for_each(screen, &swc.screens, link)
	{
		at[screen->id] = screen->base.geometry;
		at[screen->id].x = screen->place_x - origin_x;
		at[screen->id].y = screen->place_y - origin_y;
	}
	at[main->id].x = at[main->id].y = 0;
	while (more) {
		more = false;
		wl_list_for_each(screen, &swc.screens, link)
		{
			struct swc_rectangle *g = &at[screen->id];
			bool reached = false, clear = true;

			if (settled & screen_mask(screen) || !screen->placed)
				continue;
			wl_list_for_each(other, &swc.screens, link)
			{
				const struct swc_rectangle *o = &at[other->id];

				if (!(settled & screen_mask(other)) || !adjoins(g, o))
					continue;
				reached = true;
				// at the same place it shows the same, which is mirroring
				if (rectangle_overlap(g, o) && (g->x != o->x || g->y != o->y))
					clear = false;
			}
			if (reached && clear) {
				settled |= screen_mask(screen);
				more = true;
			}
		}
	}
	right = 0;
	wl_list_for_each(screen, &swc.screens, link)
		if (settled & screen_mask(screen))
			right = MAX(right, at[screen->id].x + (int32_t)at[screen->id].width);
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (settled & screen_mask(screen))
			continue;
		at[screen->id].x = right;
		at[screen->id].y = 0;
		right += (int32_t)at[screen->id].width;
	}
}

static void
screen_geometries(struct swc_rectangle *was)
{
	struct screen *screen;

	memset(was, 0, 32 * sizeof(*was));
	wl_list_for_each(screen, &swc.screens, link)
		was[screen->id] = screen->base.geometry;
}

// puts the screens in their places and tells everyone. was is from before the change that led here
static void
lay_out(const struct swc_rectangle *was)
{
	struct swc_rectangle at[32];
	struct screen *screen;
	struct output *output;
	uint32_t changed = 0;

	arrange(at);
	wl_list_for_each(screen, &swc.screens, link)
	{
		struct swc_rectangle *geom = &screen->base.geometry;

		if (memcmp(&was[screen->id], &at[screen->id], sizeof(at[0])) != 0)
			changed |= screen_mask(screen);
		geom->x = at[screen->id].x;
		geom->y = at[screen->id].y;
		screen->place_x = geom->x, screen->place_y = geom->y;
		view_move(&screen->planes.primary.view, geom->x, geom->y);
	}
	if (!changed)
		return;
#ifdef ENABLE_XWAYLAND
	xwm_screens_changed();
#endif
	if (swc.seat && swc.seat->pointer)
		pointer_screens_moved(swc.seat->pointer, was);
	layer_shell_main_changed(wl_container_of(swc.screens.next, screen, link));
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (!(changed & screen_mask(screen)))
			continue;
		layer_shell_screen_resized(screen);
		session_lock_screen_resized(screen);
		screen_update_usable_geometry(screen);
	}
	compositor_screens_moved(was);
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (!(changed & screen_mask(screen)))
			continue;
		wl_list_for_each(output, &screen->outputs, link)
			output_send_current(output);
		if (screen->handler->geometry_changed)
			screen->handler->geometry_changed(screen->handler_data);
	}
	screens_update_pointer_region();
	compositor_update_screens();
	output_management_changed();
	compositor_damage_all();
}

bool
screens_configure(const struct screen_change *changes, int count)
{
	struct swc_rectangle was[32];
	struct screen *main = NULL;
	bool ok = true;

	for (int i = 0; i < count; i++)
		if (!mode_equal(&changes[i].screen->planes.primary.mode, changes[i].mode) && !settle(changes[i].screen))
			return false;
	screen_geometries(was);
	for (int i = 0; i < count; i++) {
		const struct screen_change *c = &changes[i];
		struct screen *screen = c->screen;
		bool new_mode = !mode_equal(&screen->planes.primary.mode, c->mode);
		bool new_scale = screen->scale != c->scale || screen->transform != c->transform;

		screen->placed = true;
		screen->place_x = c->x, screen->place_y = c->y;
		if (c->x == 0 && c->y == 0 && (!main || screen == wl_container_of(swc.screens.next, screen, link)))
			main = screen;
		if (!new_mode && !new_scale)
			continue;
		screen->scale = c->scale;
		screen->transform = c->transform;
		if (new_mode) {
#ifdef ENABLE_DRM
			mouse_lock();
#endif
			screen->planes.primary.mode = *c->mode;
			screen->planes.primary.need_modeset = true;
#ifdef ENABLE_DRM
			mouse_unlock();
#endif
		}
		size_from_mode(screen);
		if (new_mode)
			compositor_screen_resized(screen);
		else
			compositor_screen_rescaled(screen);
	}
	if (main) {
		wl_list_remove(&main->link);
		wl_list_insert(&swc.screens, &main->link);
	}
	lay_out(was);
	for (int i = 0; i < count; i++) {
		struct output *output;

		wl_list_for_each(output, &changes[i].screen->outputs, link)
			output_send_current(output);
	}
	fractional_scale_update_all();
	if (swc.seat && swc.seat->pointer)
		pointer_screens_changed(swc.seat->pointer);
	output_management_changed();
	return ok;
}

void
screen_added(struct screen *screen)
{
	struct swc_rectangle was[32];
	struct output *output;

	compositor_screen_added(screen);
	screen_geometries(was);
	lay_out(was);
	screens_update_pointer_region();
	pointer_screen_added(swc.seat ? swc.seat->pointer : NULL, screen);
	wl_list_for_each(output, &screen->outputs, link)
		output_management_output_added(output);
	output_management_changed();
}

void
screen_remove(struct screen *screen)
{
	struct swc_rectangle was = screen->base.geometry;
	struct output *output;
	struct screen *heir;
	struct swc_rectangle others[32];
	bool main = swc.screens.next == &screen->link, settled = settle(screen);

	// nothing is on it any more, which its programs hear while it is still listed
	screen->base.geometry.width = screen->base.geometry.height = 0;
	compositor_update_screens();
	wl_list_remove(&screen->link);
	heir = wl_container_of(swc.screens.next, heir, link);
	layer_shell_screen_removed(screen, main ? heir : NULL);
	wl_list_for_each(output, &screen->outputs, link)
		output_management_output_removed(output);
	compositor_screen_removed(screen, &was, heir);
	drm_release_screen(screen);
	// with a frame still under way its event would find freed memory
	if (settled)
		screen_destroy(screen);
	screen_geometries(others);
	lay_out(others);
	screens_update_pointer_region();
	output_management_changed();
	compositor_update_screens();
}
#endif

#ifndef ENABLE_DRM
// a new display mode: the framebuffer, then everything sized from the screen
bool
screen_set_mode(struct screen *screen, const struct mode *mode)
{
	struct output *output;

	// the displays past the first have the one mode their framebuffer is in
	if (screen->id != 0 || !fb_set_mode(mode->fb_id))
		return false;
	screen->planes.primary.mode = *mode;
	view_set_size(&screen->planes.primary.view, swc_fb.width, swc_fb.height);
	screen->base.geometry.width = swc_fb.width;
	screen->base.geometry.height = swc_fb.height;
	compositor_screen_resized(screen);
	layer_shell_screen_resized(screen);
	session_lock_screen_resized(screen);
	screen_update_usable_geometry(screen);
	screens_update_pointer_region();
	wl_list_for_each(output, &screen->outputs, link)
		output_send_current(output);
	if (screen->handler->geometry_changed)
		screen->handler->geometry_changed(screen->handler_data);
	output_management_changed();
	return true;
}
#endif

bool
handle_motion(struct pointer_handler *handler,
              uint32_t time,
              wl_fixed_t fx,
              wl_fixed_t fy)
{
	struct screen *screen;
	int32_t x = wl_fixed_to_int(fx), y = wl_fixed_to_int(fy);

	wl_list_for_each(screen, &swc.screens, link)
	{
		if (rectangle_contains_point(&screen->base.geometry, x, y)) {
			if (screen != active_screen) {
				active_screen = screen;

				if (screen->handler->entered) {
					screen->handler->entered(screen->handler_data);
				}
			}
			break;
		}
	}

	return false;
}
