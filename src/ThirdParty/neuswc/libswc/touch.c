// touch.c - fingers on a touchscreen
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// A program that binds wl_touch gets its fingers as they are. For one that does not, and for title strips and resize
// edges, the first finger is the pointer: lifted it was a click, moved it drags.
// A finger held still is a click with the right button, for programs of both kinds. Not on the on-screen keyboard, whose
// keys are held on purpose.

#include "touch.h"
#include "compositor.h"
#include "internal.h"
#include "pointer.h"
#include "seat.h"
#include "surface.h"
#include "util.h"

#include <linux/input-event-codes.h>
#include <stdlib.h>

#define MAX_POINTS 16
// shorter than what programs with a long press of their own wait for, which is half a second: theirs would come as well
#define HOLD_MS 450
// a finger is never quite still
#define HOLD_DISTANCE 12

struct point {
	int32_t slot;
	// waiting: it will be the pointer, whether it clicks, drags or is held is not known yet
	enum { POINT_FREE, POINT_CLIENT, POINT_WAITING, POINT_POINTER, POINT_IGNORED } kind;
	struct surface *surface;
	struct wl_listener surface_destroy;
	// from the screen to the surface, fixed at the press so a window that moves under the finger does not chase it
	double dx, dy;
};

static struct {
	struct pointer *pointer;
	struct wl_list resources;
	struct point points[MAX_POINTS];
	bool pointer_frame;
	// the only finger there is, while it is still
	struct {
		struct point *point;
		struct wl_event_source *timer;
		uint32_t time;
		double x, y;
	} hold;
} touch;

static struct point *
find(int32_t slot)
{
	for (int i = 0; i < MAX_POINTS; i++)
		if (touch.points[i].kind != POINT_FREE && touch.points[i].slot == slot)
			return &touch.points[i];
	return NULL;
}

static void
forget_hold(void)
{
	touch.hold.point = NULL;
	if (touch.hold.timer)
		wl_event_source_timer_update(touch.hold.timer, 0);
}

static void
release(struct point *point)
{
	if (touch.hold.point == point)
		forget_hold();
	if (point->kind == POINT_CLIENT)
		wl_list_remove(&point->surface_destroy.link);
	point->kind = POINT_FREE;
	point->surface = NULL;
}

static void
surface_destroyed(struct wl_listener *listener, void *data)
{
	struct point *point = wl_container_of(listener, point, surface_destroy);

	(void)data;
	wl_list_remove(&point->surface_destroy.link);
	point->surface = NULL;
	point->kind = POINT_IGNORED;
	if (touch.hold.point == point)
		forget_hold();
}

static bool
takes_touch(struct wl_client *client)
{
	return wl_resource_find_for_client(&touch.resources, client) != NULL;
}

#define FOR_CLIENT(resource, client) \
	wl_resource_for_each(resource, &touch.resources) \
		if (wl_resource_get_client(resource) == (client))

static void
move_pointer(uint32_t time, double x, double y)
{
	pointer_handle_absolute_motion(touch.pointer, time, wl_fixed_from_double(x), wl_fixed_from_double(y));
	touch.pointer_frame = true;
}

static void
press_pointer(uint32_t time, uint32_t button, bool pressed)
{
	pointer_handle_button(touch.pointer, time, button, pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
	touch.pointer_frame = true;
}

// it is not held: a finger that waited is the pointer with its left button down from here on
static void
not_held(uint32_t time)
{
	struct point *point = touch.hold.point;

	forget_hold();
	if (point && point->kind == POINT_WAITING) {
		point->kind = POINT_POINTER;
		press_pointer(time, BTN_LEFT, true);
	}
}

static int
held(void *data)
{
	struct point *point = touch.hold.point;
	uint32_t time = touch.hold.time + HOLD_MS;
	double x = touch.hold.x, y = touch.hold.y;
	struct wl_resource *resource;

	(void)data;
	if (!point)
		return 0;
	forget_hold();
	if (touch.pointer->buttons.size > 0) {
		// the mouse is at work
		if (point->kind == POINT_WAITING)
			point->kind = POINT_IGNORED;
		return 0;
	}
	if (point->kind == POINT_CLIENT) {
		// for the program that finger never was
		FOR_CLIENT(resource, wl_resource_get_client(point->surface->resource))
			wl_touch_send_cancel(resource);
		wl_list_remove(&point->surface_destroy.link);
		point->surface = NULL;
	}
	// what it does until it is lifted counts no more, the menu stays
	point->kind = POINT_IGNORED;
	move_pointer(time, x, y);
	pointer_handle_frame(touch.pointer);
	press_pointer(time, BTN_RIGHT, true);
	pointer_handle_frame(touch.pointer);
	press_pointer(time, BTN_RIGHT, false);
	pointer_handle_frame(touch.pointer);
	touch.pointer_frame = false;
	return 0;
}

static void
may_be_held(struct point *point, uint32_t time, double x, double y)
{
	if (!touch.hold.timer)
		touch.hold.timer = wl_event_loop_add_timer(swc.event_loop, &held, NULL);
	touch.hold.point = point;
	touch.hold.time = time;
	touch.hold.x = x;
	touch.hold.y = y;
	if (touch.hold.timer)
		wl_event_source_timer_update(touch.hold.timer, HOLD_MS);
}

void
touch_handle_down(uint32_t time, int32_t slot, double x, double y)
{
	struct point *point = find(slot);
	struct compositor_view *view;
	bool pointer_busy, alone = true;

	if (point)
		release(point);
	not_held(time);
	pointer_busy = touch.pointer->buttons.size > 0;
	for (int i = 0; i < MAX_POINTS; i++)
		alone &= touch.points[i].kind == POINT_FREE;
	for (int i = 0; !point && i < MAX_POINTS; i++)
		if (touch.points[i].kind == POINT_FREE)
			point = &touch.points[i];
	if (!point)
		return;
	point->slot = slot;

	view = compositor_owns_point((int32_t)x, (int32_t)y) ? NULL : compositor_view_at((int32_t)x, (int32_t)y);
	if (view && view->surface && view->surface->resource && takes_touch(wl_resource_get_client(view->surface->resource))) {
		struct wl_client *client = wl_resource_get_client(view->surface->resource);
		struct wl_resource *resource;
		uint32_t serial = wl_display_next_serial(swc.display);

		point->kind = POINT_CLIENT;
		point->surface = view->surface;
		point->surface_destroy.notify = surface_destroyed;
		wl_resource_add_destroy_listener(view->surface->resource, &point->surface_destroy);
		point->dx = view->base.geometry.x - view->buffer_offset_x;
		point->dy = view->base.geometry.y - view->buffer_offset_y;
		FOR_CLIENT(resource, client)
			wl_touch_send_down(resource, serial, time, view->surface->resource, slot, wl_fixed_from_double(x - point->dx),
			                   wl_fixed_from_double(y - point->dy));
		if (alone && !pointer_busy && !view->on_screen_keyboard)
			may_be_held(point, time, x, y);
		compositor_touched(view);
		return;
	}
	// one finger alone is the pointer
	if (pointer_busy) {
		point->kind = POINT_IGNORED;
		return;
	}
	move_pointer(time, x, y);
	if (alone) {
		point->kind = POINT_WAITING;
		may_be_held(point, time, x, y);
	} else {
		point->kind = POINT_POINTER;
		press_pointer(time, BTN_LEFT, true);
	}
}

void
touch_handle_motion(uint32_t time, int32_t slot, double x, double y)
{
	struct point *point = find(slot);
	struct wl_resource *resource;

	if (!point)
		return;
	if (touch.hold.point == point) {
		double dx = x - touch.hold.x, dy = y - touch.hold.y;

		if (dx * dx + dy * dy > HOLD_DISTANCE * HOLD_DISTANCE)
			not_held(time);
	}
	if (point->kind == POINT_POINTER) {
		move_pointer(time, x, y);
	} else if (point->kind == POINT_CLIENT) {
		FOR_CLIENT(resource, wl_resource_get_client(point->surface->resource))
			wl_touch_send_motion(resource, time, slot, wl_fixed_from_double(x - point->dx), wl_fixed_from_double(y - point->dy));
	}
}

void
touch_handle_up(uint32_t time, int32_t slot)
{
	struct point *point = find(slot);
	struct wl_resource *resource;

	if (!point)
		return;
	if (touch.hold.point == point) {
		not_held(time);
		// the press on its own, before it ends
		if (point->kind == POINT_POINTER)
			pointer_handle_frame(touch.pointer);
	}
	if (point->kind == POINT_POINTER) {
		press_pointer(time, BTN_LEFT, false);
	} else if (point->kind == POINT_CLIENT) {
		struct wl_client *client = wl_resource_get_client(point->surface->resource);
		uint32_t serial = wl_display_next_serial(swc.display);

		FOR_CLIENT(resource, client) {
			wl_touch_send_up(resource, serial, time, slot);
			// its last finger leaves the client's list with this event, so the frame goes with it
			wl_touch_send_frame(resource);
		}
	}
	release(point);
}

void
touch_handle_frame(void)
{
	struct wl_client *told[MAX_POINTS];
	struct wl_resource *resource;
	int count = 0;

	if (touch.pointer_frame)
		pointer_handle_frame(touch.pointer);
	touch.pointer_frame = false;
	for (int i = 0; i < MAX_POINTS; i++) {
		struct wl_client *client;
		bool again = false;

		if (touch.points[i].kind != POINT_CLIENT)
			continue;
		client = wl_resource_get_client(touch.points[i].surface->resource);
		for (int j = 0; j < count; j++)
			again |= told[j] == client;
		if (again)
			continue;
		told[count++] = client;
		FOR_CLIENT(resource, client)
			wl_touch_send_frame(resource);
	}
}

void
touch_handle_cancel(void)
{
	struct wl_resource *resource;

	for (int i = 0; i < MAX_POINTS; i++) {
		struct point *point = &touch.points[i];

		if (point->kind == POINT_POINTER) {
			pointer_handle_button(touch.pointer, 0, BTN_LEFT, WL_POINTER_BUTTON_STATE_RELEASED);
			pointer_handle_frame(touch.pointer);
		} else if (point->kind == POINT_CLIENT) {
			FOR_CLIENT(resource, wl_resource_get_client(point->surface->resource))
				wl_touch_send_cancel(resource);
		}
		if (point->kind != POINT_FREE)
			release(point);
	}
}

static const struct wl_touch_interface touch_impl = {
	.release = destroy_resource,
};

void
touch_bind(struct wl_client *client, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &wl_touch_interface, version, id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &touch_impl, NULL, remove_resource);
	wl_list_insert(&touch.resources, wl_resource_get_link(resource));
}

void
touch_initialize(struct pointer *pointer)
{
	touch.pointer = pointer;
	wl_list_init(&touch.resources);
}
