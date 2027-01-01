// window_snap.c - windows put into a half, a quarter or the whole of a screen, by dragging them to its edge or by keys
// SPDX-License-Identifier: MIT
//
// A snapped window is an ordinary floating one that knows which edges it fills, so it can still be dragged away, which
// gives it its old size back, and resized by its edges, which ends the snap.

#include "window_snap.h"
#include "compositor.h"
#include "internal.h"
#include "keyboard.h"
#include "pd_decoration.h"
#include "pointer.h"
#include "screen.h"
#include "seat.h"
#include "swc.h"
#include "util.h"
#include "view.h"
#include "window.h"

#include <stdlib.h>
#include <wayland-server.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#define LEFT SWC_WINDOW_EDGE_LEFT
#define RIGHT SWC_WINDOW_EDGE_RIGHT
#define TOP SWC_WINDOW_EDGE_TOP
#define BOTTOM SWC_WINDOW_EDGE_BOTTOM
#define ALL (LEFT | RIGHT | TOP | BOTTOM)

// how far a drag goes before it counts, how near to an edge the pointer has to be
#define DRAG_START 8
#define EDGE_NEAR 2
// between two screens the pointer passes the edge, so there it has to wait, and may be further off
#define SHARED_NEAR 16
#define SHARED_WAIT 350
#define PREVIEW_INSET 6

static struct {
	struct window *window;
	uint32_t edges;
	struct swc_rectangle area;
	// an edge between two screens, taken once the pointer has waited there
	uint32_t waiting;
	struct swc_rectangle waiting_area;
	struct wl_event_source *timer;
} drag;

static struct screen *
screen_at(int32_t x, int32_t y)
{
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link) {
		if (rectangle_contains_point(&screen->base.geometry, x, y))
			return screen;
	}
	return NULL;
}

struct screen *
window_screen(struct window *window)
{
	const struct swc_rectangle *g = &window->view->base.geometry;
	struct screen *screen = screen_at(g->x + (int32_t)g->width / 2, g->y + (int32_t)g->height / 2);

	if (!screen && !wl_list_empty(&swc.screens))
		screen = wl_container_of(swc.screens.next, screen, link);
	return screen;
}

static struct swc_rectangle
part_of(struct swc_rectangle area, uint32_t edges)
{
	uint32_t half_w = area.width / 2, half_h = area.height / 2;

	if (!(edges & LEFT)) {
		area.x += (int32_t)half_w;
		area.width -= half_w;
	} else if (!(edges & RIGHT)) {
		area.width = half_w;
	}
	if (!(edges & TOP)) {
		area.y += (int32_t)half_h;
		area.height -= half_h;
	} else if (!(edges & BOTTOM)) {
		area.height = half_h;
	}
	return area;
}

static bool
can_snap(struct window *window)
{
	const struct swc_window *w = &window->base;

	// one that cannot change its size, or a dialog of another window, stays as it is
	if (w->parent || window->mode == WINDOW_MODE_FULLSCREEN)
		return false;
	return !(w->max_width && w->max_width <= w->min_width) && !(w->max_height && w->max_height <= w->min_height);
}

static void
ask(struct window *window, uint32_t width, uint32_t height)
{
	window->snap.asked = true;
	window->snap.width = width;
	window->snap.height = height;
	window->configure.width = width;
	window->configure.height = height;
	window->impl->configure(window, width, height);
}

static void
set_edges(struct window *window, uint32_t edges)
{
	window->snap.edges = edges;
	if (window->impl->set_snapped)
		window->impl->set_snapped(window, edges);
}

// a window that would not get as small as its part of the screen keeps to the outer edges
static void
place(struct window *window)
{
	const struct swc_rectangle *g = &window->view->base.geometry, *part = &window->snap.part;
	uint32_t edges = window->snap.edges;
	int32_t x = part->x, y = part->y;

	if (!(edges & LEFT) && !window->snap.asked)
		x += (int32_t)part->width - (int32_t)g->width;
	if (!(edges & TOP) && !window->snap.asked)
		y += (int32_t)part->height - (int32_t)g->height;
	swc_window_set_position(&window->base, x, y);
}

void
window_snap(struct window *window, uint32_t edges, struct swc_rectangle area)
{
	const struct swc_rectangle *g = &window->view->base.geometry;
	uint32_t strip = window->frame.wanted ? pd_decoration_strip_height() : 0;

	if (!can_snap(window))
		return;
	if (window->mode == WINDOW_MODE_TILED)
		swc_window_set_stacked(&window->base);
	if (!window->snap.edges) {
		window->snap.restore = window->frame.zoomed ? window->frame.unzoomed : drag.window == window ? window->move.start : *g;
		window->frame.zoomed = false;
	}
	area = part_of(area, edges);
	area.y += (int32_t)strip;
	area.height -= strip;
	window->snap.part = area;
	window->snap.restoring = false;
	set_edges(window, edges);
	if (g->width == area.width && g->height == area.height) {
		window->snap.asked = false;
	} else {
		ask(window, area.width, area.height);
		// the place waits for the picture of the new size, so both change at once
		window->configure.pending = true;
	}
	place(window);
}

void
window_unsnap(struct window *window)
{
	if (window->snap.edges)
		set_edges(window, 0);
	window->snap.asked = window->snap.restoring = false;
}

// back to the size from before, and to the place too unless the pointer holds it
static void
restore(struct window *window, bool held)
{
	struct swc_rectangle was = window->snap.restore;

	set_edges(window, 0);
	window->snap.restoring = held;
	// snapped again by the same drag, it still goes back to this
	window->move.start = was;
	window->move.pending = false;
	ask(window, was.width, was.height);
	window->configure.pending = !held;
	if (!held)
		swc_window_set_position(&window->base, was.x, was.y);
}

// a maximized window is dragged away
void
window_snap_unzoom(struct window *window)
{
	window->frame.zoomed = false;
	window->snap.restore = window->frame.unzoomed;
	restore(window, true);
}

void
window_snap_resized(struct window *window, uint32_t old_width)
{
	const struct swc_rectangle *g = &window->view->base.geometry;

	if (!window->snap.asked || !window->configure.acknowledged)
		return;
	window->snap.asked = false;
	if (window->snap.edges) {
		if (window->mode == WINDOW_MODE_STACKED)
			place(window);
	} else if (window->snap.restoring && old_width) {
		// the pointer keeps holding the same part of the title bar
		int32_t by = (int32_t)((int64_t)-window->move.offset.x * ((int32_t)old_width - (int32_t)g->width) / (int32_t)old_width);

		window->snap.restoring = false;
		window->move.offset.x += by;
		view_move(&window->view->base, g->x + by, g->y);
	}
}

static bool
fixed_size(const struct swc_window *w)
{
	return (w->max_width && w->max_width <= w->min_width) || (w->max_height && w->max_height <= w->min_height);
}

// where the window may be, below its strip
static bool
room_for(struct window *window, const struct swc_rectangle *at, struct swc_rectangle *room)
{
	struct swc_screen *wanted = window->seen && window->fit_width ? NULL : swc_window_get_wanted_screen(&window->base);
	struct screen *screen = wanted ? NULL : screen_at(at->x + (int32_t)at->width / 2, at->y + (int32_t)at->height / 2);
	uint32_t strip = window->frame.wanted ? pd_decoration_strip_height() : 0;

	// one much larger than its screen has its middle on another one, or on none
	if (!wanted && !screen && !(screen = screen_at(at->x, at->y)))
		screen = window_screen(window);
	if (!wanted && !screen)
		return false;
	*room = wanted ? wanted->usable_geometry : screen->base.usable_geometry;
	if (room->height <= strip)
		return false;
	room->y += (int32_t)strip;
	room->height -= strip;
	return true;
}

static bool
within(const struct swc_rectangle *r, const struct swc_rectangle *room)
{
	return r->x >= room->x && r->y >= room->y && r->x + (int32_t)r->width <= room->x + (int32_t)room->width &&
	       r->y + (int32_t)r->height <= room->y + (int32_t)room->height;
}

// Menus, panels and what covers the bars go where they like, so does a window AppKit made without a size to change:
// it keeps its title bar in sight by itself, and one without a title bar may be meant to cover all
static bool
may_fit(struct window *window)
{
	return window->mode == WINDOW_MODE_STACKED && !window->snap.edges && !window->snap.restoring && !window->frame.zoomed &&
	       window->view->pd_level == 0 && window->view->stack_layer == STACK_LAYER_NORMAL && window->view->base.geometry.width &&
	       !(window->places_itself && fixed_size(&window->base));
}

// an X game that makes itself exactly as large as the screen and has no strip means to cover the bars. It may have been put below them
static bool
covers_screen(struct window *window, const struct swc_rectangle *at)
{
	struct screen *screen;

	if (window->frame.wanted || window->places_itself || !window->base.placed)
		return false;
	wl_list_for_each(screen, &swc.screens, link) {
		const struct swc_rectangle *all = &screen->base.geometry;

		if (at->x == all->x && (at->y == all->y || at->y == screen->base.usable_geometry.y) && at->width == all->width && at->height == all->height)
			return true;
	}
	return false;
}

static struct swc_rectangle
next_place(struct window *window)
{
	struct swc_rectangle at = window->view->base.geometry;

	if (window->move.pending) {
		at.x = window->move.x;
		at.y = window->move.y;
	}
	if (window->snap.asked) {
		at.width = window->snap.width;
		at.height = window->snap.height;
	}
	return at;
}

void
window_fit(struct window *window)
{
	struct swc_rectangle at = next_place(window), room;
	const struct swc_window *w = &window->base;
	uint32_t width, height;

	if (!may_fit(window) || covers_screen(window, &at) || !room_for(window, &at, &room))
		return;
	window->fit_width = at.width;
	window->fit_height = at.height;
	if (within(&at, &room))
		return;
	width = MAX(MIN(at.width, room.width), w->min_width);
	height = MAX(MIN(at.height, room.height), w->min_height);
	if (!fixed_size(w) && (width != at.width || height != at.height)) {
		window->fit_width = at.width = width;
		window->fit_height = at.height = height;
		ask(window, width, height);
		// the place waits for the picture of the new size
		window->configure.pending = true;
	}
	at.x = MAX(MIN(at.x, room.x + (int32_t)room.width - (int32_t)at.width), room.x);
	at.y = MAX(MIN(at.y, room.y + (int32_t)room.height - (int32_t)at.height), room.y);
	swc_window_set_position(&window->base, at.x, at.y);
}

void
window_fit_grown(struct window *window)
{
	struct swc_rectangle at = next_place(window), was = at, room;
	bool grown = at.width > window->fit_width || at.height > window->fit_height;

	if (!window->fit_width || (at.width == window->fit_width && at.height == window->fit_height))
		return;
	was.width = window->fit_width;
	was.height = window->fit_height;
	window->fit_width = at.width;
	window->fit_height = at.height;
	// by the user's hand it may be as large as they like, and one they left partly past an edge stays there
	if (!grown || window->places_itself || window->snap.asked || window->resize.interaction.active || window->resize.settling ||
	    window->move.interaction.active || !may_fit(window) || !room_for(window, &was, &room) || !within(&was, &room))
		return;
	window_fit(window);
}

static void
show(struct window *window, uint32_t edges, struct swc_rectangle area)
{
	struct swc_rectangle part;

	if (drag.window == window && drag.edges == edges && (!edges || memcmp(&drag.area, &area, sizeof(area)) == 0))
		return;
	drag.edges = edges;
	drag.area = area;
	if (!edges) {
		compositor_preview_hide();
		return;
	}
	part = part_of(area, edges);
	part.x += PREVIEW_INSET;
	part.y += PREVIEW_INSET;
	part.width -= 2 * PREVIEW_INSET;
	part.height -= 2 * PREVIEW_INSET;
	compositor_preview_show(window->view, &part);
}

static int
handle_waited(void *data)
{
	(void)data;
	if (drag.window && drag.waiting)
		show(drag.window, drag.waiting, drag.waiting_area);
	return 0;
}

// which part of its screen the pointer asks for. shared says the edge has another screen behind it
static uint32_t
edges_at(int32_t x, int32_t y, struct swc_rectangle *area, bool *shared)
{
	struct screen *screen = screen_at(x, y);
	const struct swc_rectangle *g;
	int32_t left, right, top, quarter;
	uint32_t side = 0;

	*shared = false;
	if (!screen)
		return 0;
	g = &screen->base.geometry;
	*area = screen->base.usable_geometry;
	left = x - g->x;
	right = g->x + (int32_t)g->width - 1 - x;
	top = y - g->y;
	quarter = (int32_t)g->height / 4;
	if (left < SHARED_NEAR)
		side = LEFT, *shared = screen_at(g->x - 1, y) != NULL;
	else if (right < SHARED_NEAR)
		side = RIGHT, *shared = screen_at(g->x + (int32_t)g->width, y) != NULL;
	if (side && !*shared && (side == LEFT ? left : right) >= EDGE_NEAR)
		side = 0;
	if (side)
		return side | (top < quarter ? TOP : top >= (int32_t)g->height - quarter ? BOTTOM : TOP | BOTTOM);
	*shared = screen_at(x, g->y - 1) != NULL;
	return top < (*shared ? SHARED_NEAR : EDGE_NEAR) ? ALL : 0;
}

bool
window_snap_drag(struct window *window, int32_t x, int32_t y)
{
	struct swc_rectangle area;
	uint32_t edges;
	bool shared;

	if (drag.window != window) {
		if (abs(x - window->move.start_x) < DRAG_START && abs(y - window->move.start_y) < DRAG_START)
			return window->snap.edges != 0;
		drag.window = window;
		drag.edges = drag.waiting = 0;
		if (window->snap.edges)
			restore(window, true);
	}
	edges = compositor_snaps_windows() && can_snap(window) ? edges_at(x, y, &area, &shared) : 0;
	if (edges && shared) {
		if (edges == drag.edges)
			return false;
		if (edges != drag.waiting && drag.timer)
			wl_event_source_timer_update(drag.timer, SHARED_WAIT);
		drag.waiting = edges;
		drag.waiting_area = area;
		edges = 0;
	} else {
		drag.waiting = 0;
	}
	show(window, edges, area);
	return false;
}

void
window_snap_drop(struct window *window, int32_t x, int32_t y)
{
	uint32_t edges;

	// the last motion may have been left out as one too many
	window_snap_drag(window, x, y);
	if (drag.window != window)
		return;
	edges = drag.edges;
	if (edges)
		window_snap(window, edges, drag.area);
	window_snap_cancel(window);
}

void
window_snap_cancel(struct window *window)
{
	if (drag.window != window)
		return;
	drag.window = NULL;
	drag.edges = drag.waiting = 0;
	compositor_preview_hide();
}

void
window_snap_usable_area_changed(void)
{
	struct compositor_view *view;

	wl_list_for_each(view, compositor_views(), link) {
		struct window *window = view->window;
		struct screen *screen;

		if (window && window->snap.edges && window->mode == WINDOW_MODE_STACKED && (screen = window_screen(window)))
			window_snap(window, window->snap.edges, screen->base.usable_geometry);
	}
}

// Control-Command with the arrows: to a side, up to the whole screen or a quarter, down again to the old size
static void
handle_arrow(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	struct compositor_view *view = swc.seat->keyboard->focus.view;
	struct window *window = view ? view->window : NULL;
	uint32_t key = (uint32_t)(uintptr_t)data, now, edges, side, level;
	struct screen *screen;

	(void)time;
	(void)value;
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED || !window || window->move.interaction.active ||
	    window->resize.interaction.active || !can_snap(window) || !(screen = window_screen(window)))
		return;
	now = window->snap.edges;
	side = now & (LEFT | RIGHT);
	level = now & (TOP | BOTTOM);
	if (side == (LEFT | RIGHT))
		side = 0;
	switch (key) {
	case XKB_KEY_Left:
	case XKB_KEY_Right:
		edges = (key == XKB_KEY_Left ? LEFT : RIGHT) | (side ? level : TOP | BOTTOM);
		break;
	case XKB_KEY_Up:
		edges = !side || level == TOP ? ALL : level == BOTTOM ? side | TOP | BOTTOM : side | TOP;
		break;
	default:
		edges = !side || level == BOTTOM ? 0 : level == TOP ? side | TOP | BOTTOM : side | BOTTOM;
		break;
	}
	if (edges)
		window_snap(window, edges, screen->base.usable_geometry);
	else if (now)
		restore(window, false);
}

void
window_snap_initialize(void)
{
	static const uint32_t arrows[] = {XKB_KEY_Left, XKB_KEY_Right, XKB_KEY_Up, XKB_KEY_Down};

	drag.timer = wl_event_loop_add_timer(swc.event_loop, &handle_waited, NULL);
	for (size_t i = 0; i < ARRAY_LENGTH(arrows); i++)
		swc_add_binding(SWC_BINDING_KEY, SWC_MOD_CTRL | SWC_MOD_LOGO, arrows[i], &handle_arrow, (void *)(uintptr_t)arrows[i]);
}
