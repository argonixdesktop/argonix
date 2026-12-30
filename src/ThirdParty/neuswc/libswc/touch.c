// touch.c - fingers on a touchscreen
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// A program that binds wl_touch gets its fingers as they are. For one that does not, and for title strips and resize
// edges, the first finger is the pointer with its left button down.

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

struct point {
	int32_t slot;
	enum { POINT_FREE, POINT_CLIENT, POINT_POINTER, POINT_IGNORED } kind;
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
release(struct point *point)
{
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
}

static bool
takes_touch(struct wl_client *client)
{
	return wl_resource_find_for_client(&touch.resources, client) != NULL;
}

#define FOR_CLIENT(resource, client) \
	wl_resource_for_each(resource, &touch.resources) \
		if (wl_resource_get_client(resource) == (client))

void
touch_handle_down(uint32_t time, int32_t slot, double x, double y)
{
	struct point *point = find(slot);
	struct compositor_view *view;
	bool pointer_busy = touch.pointer->buttons.size > 0;

	if (point)
		release(point);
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
		compositor_touched(view);
		return;
	}
	// one finger alone is the pointer
	if (pointer_busy) {
		point->kind = POINT_IGNORED;
		return;
	}
	point->kind = POINT_POINTER;
	pointer_handle_absolute_motion(touch.pointer, time, wl_fixed_from_double(x), wl_fixed_from_double(y));
	pointer_handle_button(touch.pointer, time, BTN_LEFT, WL_POINTER_BUTTON_STATE_PRESSED);
	touch.pointer_frame = true;
}

void
touch_handle_motion(uint32_t time, int32_t slot, double x, double y)
{
	struct point *point = find(slot);
	struct wl_resource *resource;

	if (!point)
		return;
	if (point->kind == POINT_POINTER) {
		pointer_handle_absolute_motion(touch.pointer, time, wl_fixed_from_double(x), wl_fixed_from_double(y));
		touch.pointer_frame = true;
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
	if (point->kind == POINT_POINTER) {
		pointer_handle_button(touch.pointer, time, BTN_LEFT, WL_POINTER_BUTTON_STATE_RELEASED);
		touch.pointer_frame = true;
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
