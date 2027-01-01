/* swc: libswc/xdg_shell.c
 *
 * Copyright (c) 2014, 2018 Michael Forney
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

#include "xdg_shell.h"
#include "android.h"
#include "app_displays.h"
#include "compositor.h"
#include "internal.h"
#include "output.h"
#include "pd_decoration.h"
#include "screen.h"
#include "seat.h"
#include "surface.h"
#include "util.h"
#include "window.h"
#include "window_snap.h"

#include "xdg-shell-server-protocol.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <wayland-server.h>

struct xdg_surface {
	struct wl_resource *resource, *role;
	struct surface *surface;
	struct wl_listener surface_destroy_listener, role_destroy_listener;
	uint32_t configure_serial;
};

struct xdg_positioner {
	int32_t width, height;
	int32_t anchor_x, anchor_y;
	int32_t anchor_width, anchor_height;
	enum xdg_positioner_anchor anchor;
	enum xdg_positioner_gravity gravity;
	enum xdg_positioner_constraint_adjustment constraint;
	int32_t offset_x, offset_y;
};

struct xdg_toplevel {
	struct window window;
	struct wl_resource *resource;
	struct wl_array states;
	struct xdg_surface *xdg_surface;
	// the last configure left the size to the client, a focus change must not take it back
	bool client_sized;
	// while the first configure waits, and its size
	struct wl_event_source *first;
	int32_t first_width, first_height;
};

struct xdg_popup {
	struct wl_resource *resource;
	struct xdg_surface *xdg_surface;
	struct xdg_positioner positioner;
	struct compositor_view *view;
};

/* xdg_positioner */
static void
destroy_positioner(struct wl_resource *resource)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	free(positioner);
}

static void
set_size(struct wl_client *client, struct wl_resource *resource, int32_t width,
         int32_t height)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	if (width <= 0 || height <= 0) {
		wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT,
		                       "invalid size");
		return;
	}
	positioner->width = width;
	positioner->height = height;
}

static void
set_anchor_rect(struct wl_client *client, struct wl_resource *resource,
                int32_t x, int32_t y, int32_t width, int32_t height)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	if (width <= 0 || height <= 0) {
		wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT,
		                       "invalid anchor size");
		return;
	}
	positioner->anchor_x = x;
	positioner->anchor_y = y;
	positioner->anchor_width = width;
	positioner->anchor_height = height;
}

static void
set_anchor(struct wl_client *client, struct wl_resource *resource,
           uint32_t anchor)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	positioner->anchor = anchor;
}

static void
set_gravity(struct wl_client *client, struct wl_resource *resource,
            uint32_t gravity)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	positioner->gravity = gravity;
}

static void
set_constraint_adjustment(struct wl_client *client,
                          struct wl_resource *resource, uint32_t constraint)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	positioner->constraint = constraint;
}

static void
set_offset(struct wl_client *client, struct wl_resource *resource, int32_t x,
           int32_t y)
{
	struct xdg_positioner *positioner = wl_resource_get_user_data(resource);

	positioner->offset_x = x;
	positioner->offset_y = y;
}

static const struct xdg_positioner_interface positioner_impl = {
    .destroy = destroy_resource,
    .set_size = set_size,
    .set_anchor_rect = set_anchor_rect,
    .set_anchor = set_anchor,
    .set_gravity = set_gravity,
    .set_constraint_adjustment = set_constraint_adjustment,
    .set_offset = set_offset,
};

static struct swc_rectangle
calculate_position(struct xdg_positioner *positioner)
{
	struct swc_rectangle r = {
	    .x = positioner->offset_x,
	    .y = positioner->offset_y,
	    .width = positioner->width,
	    .height = positioner->height,
	};

	switch (positioner->anchor) {
	case XDG_POSITIONER_ANCHOR_TOP:
	case XDG_POSITIONER_ANCHOR_TOP_LEFT:
	case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
		r.y += positioner->anchor_y;
		break;
	case XDG_POSITIONER_ANCHOR_BOTTOM:
	case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
	case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
		r.y += positioner->anchor_y + positioner->anchor_height;
		break;
	default:
		r.y += positioner->anchor_y + positioner->anchor_height / 2;
	}
	switch (positioner->anchor) {
	case XDG_POSITIONER_ANCHOR_LEFT:
	case XDG_POSITIONER_ANCHOR_TOP_LEFT:
	case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
		r.x += positioner->anchor_x;
		break;
	case XDG_POSITIONER_ANCHOR_RIGHT:
	case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
	case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
		r.x += positioner->anchor_x + positioner->anchor_width;
		break;
	default:
		r.x += positioner->anchor_x + positioner->anchor_width / 2;
	}

	switch (positioner->gravity) {
	case XDG_POSITIONER_GRAVITY_TOP:
	case XDG_POSITIONER_GRAVITY_TOP_LEFT:
	case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
		r.y -= r.height;
		break;
	case XDG_POSITIONER_GRAVITY_BOTTOM:
	case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
	case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT:
		break;
	default:
		r.y -= r.height / 2;
	}
	switch (positioner->gravity) {
	case XDG_POSITIONER_GRAVITY_LEFT:
	case XDG_POSITIONER_GRAVITY_TOP_LEFT:
	case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
		r.x -= r.width;
		break;
	case XDG_POSITIONER_GRAVITY_RIGHT:
	case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
	case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT:
		break;
	default:
		r.x -= r.width / 2;
	}

	return r;
}

// the same spot on the other side, for a menu that finds no room on this one
static void
flip_positioner(struct xdg_positioner *p, bool vertical)
{
	// by the numbers of the protocol, those of the gravity are the same
	static const uint8_t upside[] = { 0, 2, 1, 3, 4, 6, 5, 8, 7 }, sideways[] = { 0, 1, 2, 4, 3, 7, 8, 5, 6 };
	const uint8_t *other = vertical ? upside : sideways;

	if (p->anchor < ARRAY_LENGTH(upside))
		p->anchor = other[p->anchor];
	if (p->gravity < ARRAY_LENGTH(upside))
		p->gravity = other[p->gravity];
	if (vertical)
		p->offset_y = -p->offset_y;
	else
		p->offset_x = -p->offset_x;
}

// moves what is from *at on and size long into the room there is, its beginning stays in sight
static void
slide_into(int32_t *at, int32_t size, int32_t from, int32_t room)
{
	if (*at + size > from + room)
		*at = from + room - size;
	if (*at < from)
		*at = from;
}

static void
shrink_into(int32_t *at, uint32_t *size, int32_t from, int32_t room)
{
	int32_t start = MAX(*at, from), end = MIN(*at + (int32_t)*size, from + room);

	// one that is outside altogether keeps its size, none is not allowed
	if (end > start) {
		*at = start;
		*size = end - start;
	}
}

// the display a menu belongs to: the one with the place it opens from, or else the nearest
static struct screen *
screen_near(int32_t x, int32_t y)
{
	struct screen *screen, *best = NULL;
	int64_t nearest = INT64_MAX;

	wl_list_for_each(screen, &swc.screens, link) {
		const struct swc_rectangle *g = &screen->base.geometry;
		int64_t dx = MAX(MAX(g->x - x, x - (g->x + (int32_t)g->width - 1)), 0);
		int64_t dy = MAX(MAX(g->y - y, y - (g->y + (int32_t)g->height - 1)), 0);

		if (dx * dx + dy * dy < nearest) {
			nearest = dx * dx + dy * dy;
			best = screen;
		}
	}
	return best;
}

// where a menu goes so that all of it can be seen, as far as its program allows: on the other side, moved, or smaller.
// x and y are where its parent is, bars whether it is in front of the menu bar and the Dock
static struct swc_rectangle
fit_position(const struct xdg_positioner *positioner, int32_t x, int32_t y, bool bars)
{
	struct xdg_positioner p = *positioner, flipped;
	struct swc_rectangle r = calculate_position(&p), other;
	struct screen *screen = screen_near(x + p.anchor_x + p.anchor_width / 2, y + p.anchor_y + p.anchor_height / 2);
	struct swc_rectangle room;

	if (!screen)
		return r;
	room = bars ? screen->base.geometry : screen->base.usable_geometry;
	room.x -= x;
	room.y -= y;
#define OUTSIDE(r, at, size) ((r).at < room.at || (r).at + (int32_t)(r).size > room.at + (int32_t)room.size)
	if (OUTSIDE(r, x, width) && (p.constraint & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X)) {
		flipped = p;
		flip_positioner(&flipped, false);
		other = calculate_position(&flipped);
		if (!OUTSIDE(other, x, width))
			r.x = other.x;
	}
	if (OUTSIDE(r, y, height) && (p.constraint & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y)) {
		flipped = p;
		flip_positioner(&flipped, true);
		other = calculate_position(&flipped);
		if (!OUTSIDE(other, y, height))
			r.y = other.y;
	}
	if (OUTSIDE(r, x, width) && (p.constraint & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X))
		slide_into(&r.x, r.width, room.x, room.width);
	if (OUTSIDE(r, y, height) && (p.constraint & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y))
		slide_into(&r.y, r.height, room.y, room.height);
	if (OUTSIDE(r, x, width) && (p.constraint & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_X))
		shrink_into(&r.x, &r.width, room.x, room.width);
	if (OUTSIDE(r, y, height) && (p.constraint & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y))
		shrink_into(&r.y, &r.height, room.y, room.height);
#undef OUTSIDE
	return r;
}

/* xdg_toplevel */
static void
destroy_toplevel(struct wl_resource *resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	if (toplevel->first)
		wl_event_source_remove(toplevel->first);

	android_left(&toplevel->window);
	android_drop(&toplevel->window, false);
	window_finalize(&toplevel->window);
	free(toplevel);
}

static bool
add_state(struct xdg_toplevel *toplevel, uint32_t state)
{
	uint32_t *current_state;

	wl_array_for_each(current_state, &toplevel->states)
	{
		if (*current_state == state) {
			return false;
		}
	}

	if (!(current_state = wl_array_add(&toplevel->states, sizeof(state)))) {
		WARNING("xdg_toplevel: Failed to allocate new state\n");
		return false;
	}

	*current_state = state;
	return true;
}

static bool
remove_state(struct xdg_toplevel *toplevel, uint32_t state)
{
	uint32_t *current_state;

	wl_array_for_each(current_state, &toplevel->states)
	{
		if (*current_state == state) {
			array_remove(&toplevel->states, current_state, sizeof(state));
			return true;
		}
	}

	return false;
}

static uint32_t
send_configure(struct xdg_toplevel *toplevel, int32_t width, int32_t height)
{
	uint32_t serial = wl_display_next_serial(swc.display);

	if (width < 0) {
		width = toplevel->window.configure.width;
	}
	if (height < 0) {
		height = toplevel->window.configure.height;
	}

	// SWC_INPUT_TRACE=1: every configure and who asked for it
	if (getenv("SWC_INPUT_TRACE"))
		fprintf(stderr, "neuswc: configure %p %dx%d mode %u from %p base %p\n", (void *)toplevel, width, height,
		        toplevel->window.mode, __builtin_return_address(0), (void *)&send_configure);
	toplevel->client_sized = (width == 0 && height == 0) || toplevel->window.android.is;
	// a size here is that of Android's whole display. The same one again changes nothing there
	if (toplevel->window.android.is || android_itself(toplevel->window.base.app_id))
		android_display(&width, &height);
	if (toplevel->first) {
		toplevel->first_width = width;
		toplevel->first_height = height;
		return serial;
	}
	xdg_toplevel_send_configure(toplevel->resource, width, height,
	                            &toplevel->states);
	xdg_surface_send_configure(toplevel->xdg_surface->resource, serial);

	return serial;
}

// The first configure waits until the requests that came with the new window are carried out. A client decides by it
// whether it draws its own title bar, and the answer to that comes from the decoration it asks for in between
static void
send_first_configure(void *data)
{
	struct xdg_toplevel *toplevel = data;
	bool asked = !toplevel->window.configure.acknowledged;

	toplevel->first = NULL;
	uint32_t serial = send_configure(toplevel, toplevel->first_width, toplevel->first_height);
	if (asked)
		toplevel->xdg_surface->configure_serial = serial;
}

static void
configure(struct window *window, uint32_t width, uint32_t height)
{
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);

	window->configure.acknowledged = false;
	if (window->android.is) {
		android_resize(window, width, height);
		return;
	}
	toplevel->xdg_surface->configure_serial =
	    send_configure(toplevel, width, height);
}

static void
focus(struct window *window)
{
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);
	uint32_t width = window->view->base.geometry.width;
	uint32_t height = window->view->base.geometry.height;

	add_state(toplevel, XDG_TOPLEVEL_STATE_ACTIVATED);
	// the view still has the old size until the client commits, sending it would undo the client's choice
	if (toplevel->client_sized && window->mode == WINDOW_MODE_STACKED)
		width = height = 0;
	// it has been told a size it has not drawn yet
	if (window->snap.asked) {
		width = window->snap.width;
		height = window->snap.height;
	}
	/* dont send  0x0 on focus change */
	send_configure(toplevel, width ? (int32_t)width : -1,
	               height ? (int32_t)height : -1);
}

static void
unfocus(struct window *window)
{
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);
	uint32_t width = window->view->base.geometry.width;
	uint32_t height = window->view->base.geometry.height;

	remove_state(toplevel, XDG_TOPLEVEL_STATE_ACTIVATED);
	// the view still has the old size until the client commits, sending it would undo the client's choice
	if (toplevel->client_sized && window->mode == WINDOW_MODE_STACKED)
		width = height = 0;
	// it has been told a size it has not drawn yet
	if (window->snap.asked) {
		width = window->snap.width;
		height = window->snap.height;
	}
	send_configure(toplevel, width ? (int32_t)width : -1,
	               height ? (int32_t)height : -1);
}

static void
close_(struct window *window)
{
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);

	xdg_toplevel_send_close(toplevel->resource);
}

static void
set_mode(struct window *window, unsigned mode)
{
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);

	switch (window->mode) {
	case WINDOW_MODE_TILED:
		remove_state(toplevel, XDG_TOPLEVEL_STATE_MAXIMIZED);
		break;
	case WINDOW_MODE_FULLSCREEN:
		remove_state(toplevel, XDG_TOPLEVEL_STATE_FULLSCREEN);
		break;
	}

	switch (mode) {
	case WINDOW_MODE_TILED:
		add_state(toplevel, XDG_TOPLEVEL_STATE_MAXIMIZED);
		break;
	case WINDOW_MODE_FULLSCREEN:
		add_state(toplevel, XDG_TOPLEVEL_STATE_FULLSCREEN);
		break;
	}

	send_configure(toplevel, -1, -1);
}

// goes out with the size that follows
static void
set_snapped(struct window *window, uint32_t edges)
{
	static const uint32_t states[][2] = {
	    {SWC_WINDOW_EDGE_LEFT, XDG_TOPLEVEL_STATE_TILED_LEFT},
	    {SWC_WINDOW_EDGE_RIGHT, XDG_TOPLEVEL_STATE_TILED_RIGHT},
	    {SWC_WINDOW_EDGE_TOP, XDG_TOPLEVEL_STATE_TILED_TOP},
	    {SWC_WINDOW_EDGE_BOTTOM, XDG_TOPLEVEL_STATE_TILED_BOTTOM},
	};
	struct xdg_toplevel *toplevel = wl_container_of(window, toplevel, window);

	if (wl_resource_get_version(toplevel->resource) < XDG_TOPLEVEL_STATE_TILED_LEFT_SINCE_VERSION)
		return;
	for (size_t i = 0; i < ARRAY_LENGTH(states); i++) {
		if (edges & states[i][0])
			add_state(toplevel, states[i][1]);
		else
			remove_state(toplevel, states[i][1]);
	}
}

static const struct window_impl toplevel_window_impl = {
    .configure = configure,
    .focus = focus,
    .unfocus = unfocus,
    .close = close_,
    .set_mode = set_mode,
    .set_snapped = set_snapped,
};

static void
set_parent(struct wl_client *client, struct wl_resource *resource,
           struct wl_resource *parent_resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource),
	                    *parent = NULL;

	if (parent_resource) {
		parent = wl_resource_get_user_data(parent_resource);
	}
	window_set_parent(&toplevel->window, parent ? &parent->window : NULL);
}

static void
set_title(struct wl_client *client, struct wl_resource *resource,
          const char *title)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	window_set_title(&toplevel->window, title, -1);
}

static void
set_app_id(struct wl_client *client, struct wl_resource *resource,
           const char *app_id)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	window_set_app_id(&toplevel->window, app_id);
	if (!android_app(app_id) || toplevel->window.android.is)
		return;
	toplevel->window.android.is = true;
	android_client(client, true);
	toplevel->xdg_surface->surface->cut = true;
	toplevel->xdg_surface->surface->has_window_geometry = false;
	// it always asks to fill the screen, for the clear surface around its window
	if (toplevel->window.frame.zoomed) {
		toplevel->window.frame.zoomed = false;
		swc_window_set_stacked(&toplevel->window.base);
		toplevel->window.base.placed = false;
	}
	if (android_keyboard(app_id)) {
		// the desktop has its own, for every program. This one would lie over the whole display
		window_unmanage(&toplevel->window);
		swc_window_hide(&toplevel->window.base);
	} else
		android_back(&toplevel->window);
}

static void
show_window_menu(struct wl_client *client, struct wl_resource *resource,
                 struct wl_resource *seat, uint32_t serial, int32_t x,
                 int32_t y)
{
}

static void
move(struct wl_client *client, struct wl_resource *resource,
     struct wl_resource *seat, uint32_t serial)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	struct button *button;

	button = pointer_get_button(swc.seat->pointer, serial);
	if (button) {
		window_begin_move(&toplevel->window, button);
	}
}

static void
resize(struct wl_client *client, struct wl_resource *resource,
       struct wl_resource *seat, uint32_t serial, uint32_t edges)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	struct button *button;

	button = pointer_get_button(swc.seat->pointer, serial);
	if (button) {
		window_begin_resize(&toplevel->window, edges, button);
	}
}

static void
set_max_size(struct wl_client *client, struct wl_resource *resource,
             int32_t width, int32_t height)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	toplevel->window.base.max_width = (uint32_t)MAX(width, 0);
	toplevel->window.base.max_height = (uint32_t)MAX(height, 0);
}

static void
set_min_size(struct wl_client *client, struct wl_resource *resource,
             int32_t width, int32_t height)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	toplevel->window.base.min_width = (uint32_t)MAX(width, 0);
	toplevel->window.base.min_height = (uint32_t)MAX(height, 0);
}

static void
set_maximized(struct wl_client *client, struct wl_resource *resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	// the same as the button in the title bar, which then also takes it back
	if (!toplevel->window.android.is)
		pd_decoration_set_zoomed(&toplevel->window, true);
}

static void
unset_maximized(struct wl_client *client, struct wl_resource *resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	if (toplevel->window.android.is)
		return;
	window_unsnap(&toplevel->window);
	// the program goes on with a size of its own
	toplevel->window.frame.zoomed = false;
	swc_window_set_stacked(&toplevel->window.base);
	swc_window_show(&toplevel->window.base);
}

static void
set_fullscreen(struct wl_client *client, struct wl_resource *resource,
               struct wl_resource *output)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);
	struct screen *screen;

	struct output *wanted = output ? wl_resource_get_user_data(output) : NULL;

	// the display it asks for, or else the one it is on
	screen = wanted && wanted->screen ? wanted->screen : app_display_or_own(&toplevel->window);
	if (screen)
		swc_window_set_fullscreen(&toplevel->window.base, &screen->base);
}

static void
unset_fullscreen(struct wl_client *client, struct wl_resource *resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	swc_window_unset_fullscreen(&toplevel->window.base);
}

static void
set_minimized(struct wl_client *client, struct wl_resource *resource)
{
	struct xdg_toplevel *toplevel = wl_resource_get_user_data(resource);

	window_set_minimized(&toplevel->window, true);
}

static const struct xdg_toplevel_interface toplevel_impl;

struct window *
xdg_toplevel_window(struct wl_resource *resource)
{
	struct xdg_toplevel *toplevel;

	if (!resource || !wl_resource_instance_of(resource, &xdg_toplevel_interface, &toplevel_impl))
		return NULL;
	toplevel = wl_resource_get_user_data(resource);
	return toplevel ? &toplevel->window : NULL;
}

static const struct xdg_toplevel_interface toplevel_impl = {
    .destroy = destroy_resource,
    .set_parent = set_parent,
    .set_title = set_title,
    .set_app_id = set_app_id,
    .show_window_menu = show_window_menu,
    .move = move,
    .resize = resize,
    .set_max_size = set_max_size,
    .set_min_size = set_min_size,
    .set_maximized = set_maximized,
    .unset_maximized = unset_maximized,
    .set_fullscreen = set_fullscreen,
    .unset_fullscreen = unset_fullscreen,
    .set_minimized = set_minimized,
};

static struct xdg_toplevel *
xdg_toplevel_new(struct wl_client *client, uint32_t version, uint32_t id,
                 struct xdg_surface *xdg_surface)
{
	struct xdg_toplevel *toplevel;

	toplevel = calloc(1, sizeof(*toplevel));
	if (!toplevel) {
		goto error0;
	}
	toplevel->xdg_surface = xdg_surface;
	toplevel->resource =
	    wl_resource_create(client, &xdg_toplevel_interface, version, id);
	if (!toplevel->resource) {
		goto error1;
	}
	if (!surface_set_role(xdg_surface->surface, toplevel->resource)) {
		goto error2;
	}
	if (!window_initialize(&toplevel->window, &toplevel_window_impl,
	                       xdg_surface->surface)) {
		goto error2;
	}
	toplevel->window.frame.silent = true;
	wl_array_init(&toplevel->states);
	toplevel->window.android.waits = toplevel->window.base.no_focus = android_client(client, false);
	toplevel->first = wl_event_loop_add_idle(swc.event_loop, &send_first_configure, toplevel);
	wl_resource_set_implementation(toplevel->resource, &toplevel_impl, toplevel,
	                               &destroy_toplevel);
	window_manage(&toplevel->window);

	return toplevel;

error2:
	wl_resource_destroy(toplevel->resource);
	free(toplevel);
error1:
error0:
	return NULL;
}

/* xdg_popup */
static void
destroy_popup(struct wl_resource *resource)
{
	struct xdg_popup *popup = wl_resource_get_user_data(resource);

	compositor_view_destroy(popup->view);
	free(popup);
}

static void
grab(struct wl_client *client, struct wl_resource *resource,
     struct wl_resource *seat, uint32_t serial)
{
}

static const struct xdg_popup_interface popup_impl = {
    .destroy = destroy_resource,
    .grab = grab,
};

static struct xdg_popup *
xdg_popup_new(struct wl_client *client, uint32_t version, uint32_t id,
              struct xdg_surface *xdg_surface, struct xdg_surface *parent,
              struct xdg_positioner *positioner)
{
	struct xdg_popup *popup;
	struct compositor_view *parent_view =
	    compositor_view(parent->surface->view);
	uint32_t serial = wl_display_next_serial(swc.display);
	struct swc_rectangle rect;
	int32_t x, y;

	if (!parent_view) {
		goto error0;
	}
	popup = calloc(1, sizeof(*popup));
	if (!popup) {
		goto error0;
	}
	popup->xdg_surface = xdg_surface;
	popup->positioner = *positioner;
	popup->resource =
	    wl_resource_create(client, &xdg_popup_interface, version, id);
	if (!popup->resource) {
		goto error1;
	}
	if (!surface_set_role(xdg_surface->surface, popup->resource)) {
		goto error2;
	}
	popup->view = compositor_create_view(xdg_surface->surface);
	if (!popup->view) {
		goto error3;
	}
	wl_resource_set_implementation(popup->resource, &popup_impl, popup,
	                               &destroy_popup);

	// places are told from the parent's window, and that is what a view's place is too, a shadow is outside of it
	x = parent_view->base.geometry.x;
	y = parent_view->base.geometry.y;
	rect = fit_position(positioner, x, y, parent_view->stack_layer == STACK_LAYER_OVERLAY);
	compositor_view_set_parent(popup->view, parent_view);
	// the menu of a window in front of the bars is there too
	if (parent_view->stack_layer == STACK_LAYER_OVERLAY)
		compositor_view_set_stack_layer(popup->view, STACK_LAYER_OVERLAY, true);
	view_move(&popup->view->base, x + rect.x, y + rect.y);
	xdg_popup_send_configure(popup->resource, rect.x, rect.y, rect.width,
	                         rect.height);
	xdg_surface_send_configure(xdg_surface->resource, serial);

	return popup;

error3:
	wl_resource_destroy(popup->resource);
error2:
	free(popup);
error1:
error0:
	return NULL;
}

/* xdg_surface */
static void
get_toplevel(struct wl_client *client, struct wl_resource *resource,
             uint32_t id)
{
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);
	struct xdg_toplevel *toplevel;

	if (xdg_surface->role) {
		wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
		                       "surface already has a role");
		return;
	}
	if (xdg_surface->surface->role) {
		wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
		                       "surface already has a role");
		return;
	}
	toplevel = xdg_toplevel_new(client, wl_resource_get_version(resource), id,
	                            xdg_surface);
	if (!toplevel) {
		wl_client_post_no_memory(client);
		return;
	}
	xdg_surface->role = toplevel->resource;
	wl_resource_add_destroy_listener(xdg_surface->role,
	                                 &xdg_surface->role_destroy_listener);
}

static void
get_popup(struct wl_client *client, struct wl_resource *resource, uint32_t id,
          struct wl_resource *parent_resource,
          struct wl_resource *positioner_resource)
{
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);
	struct xdg_surface *parent = wl_resource_get_user_data(parent_resource);
	struct xdg_positioner *positioner =
	    wl_resource_get_user_data(positioner_resource);
	struct xdg_popup *popup;

	if (xdg_surface->role) {
		wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
		                       "surface already has a role");
		return;
	}
	if (xdg_surface->surface->role) {
		wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
		                       "surface already has a role");
		return;
	}
	popup = xdg_popup_new(client, wl_resource_get_version(resource), id,
	                      xdg_surface, parent, positioner);
	if (!popup) {
		wl_client_post_no_memory(client);
		return;
	}
	xdg_surface->role = popup->resource;
	wl_resource_add_destroy_listener(xdg_surface->role,
	                                 &xdg_surface->role_destroy_listener);
}

static void
ack_configure(struct wl_client *client, struct wl_resource *resource,
              uint32_t serial)
{
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);
	struct xdg_toplevel *toplevel;

	// a popup has no window that waits for its answer
	if (!xdg_surface->role || !wl_resource_instance_of(xdg_surface->role, &xdg_toplevel_interface, &toplevel_impl))
		return;
	toplevel = wl_resource_get_user_data(xdg_surface->role);
	if (toplevel && serial == xdg_surface->configure_serial)
		toplevel->window.configure.acknowledged = true;
}

static void
set_window_geometry(struct wl_client *client, struct wl_resource *resource,
                    int32_t x, int32_t y, int32_t width, int32_t height)
{
	(void)client;
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);
	struct surface *surface = xdg_surface->surface;

	if (surface->cut)
		return;
	if (width <= 0 || height <= 0) {
		surface->has_window_geometry = false;
		return;
	}

	surface->has_window_geometry = true;
	surface->window_x = x;
	surface->window_y = y;
	surface->window_width = width;
	surface->window_height = height;
	// a popup was put where its window goes, not its shadow
	if (xdg_surface->role && wl_resource_instance_of(xdg_surface->role, &xdg_popup_interface, &popup_impl))
		return;
	if (!surface->window_geometry_applied && surface->view &&
	    (x != 0 || y != 0)) {
		struct swc_rectangle *geom = &surface->view->geometry;
		view_move(surface->view, geom->x - x, geom->y - y);
		surface->window_geometry_applied = true;
	}
}

static const struct xdg_surface_interface xdg_surface_impl = {
    .destroy = destroy_resource,
    .get_toplevel = get_toplevel,
    .get_popup = get_popup,
    .ack_configure = ack_configure,
    .set_window_geometry = set_window_geometry,
};

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct xdg_surface *xdg_surface =
	    wl_container_of(listener, xdg_surface, surface_destroy_listener);

	wl_resource_destroy(xdg_surface->resource);
}

static void
handle_role_destroy(struct wl_listener *listener, void *data)
{
	struct xdg_surface *xdg_surface =
	    wl_container_of(listener, xdg_surface, role_destroy_listener);

	xdg_surface->role = NULL;
}

static void
destroy_xdg_surface(struct wl_resource *resource)
{
	struct xdg_surface *xdg_surface = wl_resource_get_user_data(resource);

	wl_list_remove(&xdg_surface->surface_destroy_listener.link);
	if (xdg_surface->role) {
		wl_resource_destroy(xdg_surface->role);
	}
	free(xdg_surface);
}

static struct xdg_surface *
xdg_surface_new(struct wl_client *client, uint32_t version, uint32_t id,
                struct surface *surface)
{
	struct xdg_surface *xdg_surface;

	xdg_surface = calloc(1, sizeof(*xdg_surface));
	if (!xdg_surface) {
		goto error0;
	}
	xdg_surface->resource =
	    wl_resource_create(client, &xdg_surface_interface, version, id);
	if (!xdg_surface->resource) {
		goto error1;
	}
	xdg_surface->surface = surface;
	xdg_surface->surface_destroy_listener.notify = &handle_surface_destroy;
	xdg_surface->role = NULL;
	xdg_surface->role_destroy_listener.notify = &handle_role_destroy;
	wl_resource_add_destroy_listener(surface->resource,
	                                 &xdg_surface->surface_destroy_listener);
	wl_resource_set_implementation(xdg_surface->resource, &xdg_surface_impl,
	                               xdg_surface, destroy_xdg_surface);

	return xdg_surface;

error1:
	free(xdg_surface);
error0:
	return NULL;
}

/* xdg_shell */
static void
create_positioner(struct wl_client *client, struct wl_resource *resource,
                  uint32_t id)
{
	struct xdg_positioner *positioner;
	struct wl_resource *positioner_resource;
	uint32_t version;

	positioner = calloc(1, sizeof(*positioner));
	if (!positioner) {
		goto error0;
	}

	version = wl_resource_get_version(resource);
	positioner_resource =
	    wl_resource_create(client, &xdg_positioner_interface, version, id);
	if (!positioner_resource) {
		goto error1;
	}
	wl_resource_set_implementation(positioner_resource, &positioner_impl,
	                               positioner, &destroy_positioner);
	return;

error1:
	free(positioner);
error0:
	wl_resource_post_no_memory(resource);
}

static void
get_xdg_surface(struct wl_client *client, struct wl_resource *resource,
                uint32_t id, struct wl_resource *surface_resource)
{
	struct xdg_surface *xdg_surface;
	struct surface *surface = wl_resource_get_user_data(surface_resource);

	xdg_surface =
	    xdg_surface_new(client, wl_resource_get_version(resource), id, surface);
	if (!xdg_surface) {
		wl_client_post_no_memory(client);
	}
}

static void
pong(struct wl_client *client, struct wl_resource *resource, uint32_t serial)
{
}

static const struct xdg_wm_base_interface wm_base_impl = {
    .destroy = destroy_resource,
    .create_positioner = create_positioner,
    .get_xdg_surface = get_xdg_surface,
    .pong = pong,
};

static void
bind_wm_base(struct wl_client *client, void *data, uint32_t version,
             uint32_t id)
{
	struct wl_resource *resource;

	resource = wl_resource_create(client, &xdg_wm_base_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &wm_base_impl, NULL, NULL);
}

struct wl_global *
xdg_shell_create(struct wl_display *display)
{
	// version 2 has the states of a window that fills some edges of the screen
	return wl_global_create(display, &xdg_wm_base_interface, 2, NULL,
	                        &bind_wm_base);
}
