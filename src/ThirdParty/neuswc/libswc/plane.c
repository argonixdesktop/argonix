/* swc: libswc/plane.c
 *
 * Copyright (c) 2019 Michael Forney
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

#include "plane.h"
#include "compositor.h"
#include "drm.h"
#include "event.h"
#include "internal.h"
#include "mouse.h"
#include "screen.h"
#include "util.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <wld/drm.h>
#include <wld/wld.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

enum plane_property {
	PLANE_TYPE,
	PLANE_FB_ID,
	PLANE_IN_FENCE_FD,
	PLANE_CRTC_ID,
	PLANE_CRTC_X,
	PLANE_CRTC_Y,
	PLANE_CRTC_W,
	PLANE_CRTC_H,
	PLANE_SRC_X,
	PLANE_SRC_Y,
	PLANE_SRC_W,
	PLANE_SRC_H,
};

void
cursor_corner(const struct cursor_place *place, wl_fixed_t x, wl_fixed_t y, int32_t *left, int32_t *top)
{
	pixman_box32_t box;

	// the pixel the hot spot is in goes on the pixel the pointer is in
	box.x1 = (int32_t)floor((wl_fixed_to_double(x) - place->x) * place->scale) - place->hot_x;
	box.y1 = (int32_t)floor((wl_fixed_to_double(y) - place->y) * place->scale) - place->hot_y;
	box.x2 = box.x1 + place->width;
	box.y2 = box.y1 + place->height;
	box = wld_turn_box(box, place->transform, (int32_t)place->display_width, (int32_t)place->display_height);
	*left = box.x1;
	*top = box.y1;
}

// radeon and other drivers without atomic modesetting have no cursor planes. The kernel keeps the picture, moving it is a call of its own
static bool
show_legacy(struct plane *plane)
{
	int fd = plane->card->fd;
	uint32_t crtc = plane->screen->crtc, handle = plane->held ? 0 : plane->handle;

	if (plane->redraw) {
		// the whole buffer, which has the size the driver asks for
		if (drmModeSetCursor(fd, crtc, handle, handle ? plane->card->cursor_w : 0, handle ? plane->card->cursor_h : 0) < 0)
			return false;
		plane->redraw = false;
	}
	return !handle || drmModeMoveCursor(fd, crtc, plane->at_x, plane->at_y) == 0;
}

static bool
show(struct plane *plane)
{
	uint32_t w = plane->view.geometry.width, h = plane->view.geometry.height;

	if (!plane->screen)
		return false;
	bool held = compositor_holds_picture();

	plane->redraw |= plane->held != held;
	plane->held = held;
	plane->changed = false;
	if (plane->card->cursor_with_frames) {
		plane->dirty = true;
		primary_plane_cursor_changed(&plane->screen->planes.primary);
		return true;
	}
	if (!swc.active) {
		plane->changed = true;
	} else if (plane->legacy) {
		if (!show_legacy(plane)) {
			plane->changed = true;
			ERROR("Could not set cursor: %s\n", strerror(errno));
			return false;
		}
	} else if (drmModeSetPlane(plane->card->fd, plane->id, plane->screen->crtc, plane->held ? 0 : plane->fb, 0, plane->at_x,
	                           plane->at_y, w, h, 0, 0, w << 16, h << 16) < 0) {
		plane->changed = true;
		ERROR("Could not set cursor: %s\n", strerror(errno));
		return false;
	}
	return true;
}

static void
find_corner(struct plane *plane)
{
	int32_t left, top;
	wl_fixed_t x, y;

	mouse_position(&x, &y);
	cursor_corner(&plane->place, x, y, &left, &top);
	plane->changed |= left != plane->at_x || top != plane->at_y;
	plane->at_x = left;
	plane->at_y = top;
}

void
plane_follow(struct plane *plane)
{
	find_corner(plane);
	if (plane->changed)
		show(plane);
}

void
plane_place(struct plane *plane, const struct cursor_place *place, wl_fixed_t x, wl_fixed_t y)
{
	cursor_corner(place, x, y, &plane->x, &plane->y);
	mouse_lock();
	plane->place = *place;
	mouse_add_plane(plane);
	mouse_unlock();
}

static bool
update(struct view *view)
{
	struct plane *plane = wl_container_of(view, plane, view);
	bool shown = true;

	mouse_lock();
	find_corner(plane);
	if (plane->changed || plane->held != compositor_holds_picture())
		shown = show(plane);
	mouse_unlock();
	return shown;
}

bool
plane_commit(struct plane *plane, drmModeAtomicReq *request)
{
	const struct mode *mode = &plane->screen->planes.primary.mode;
	int32_t w = (int32_t)plane->view.geometry.width, h = (int32_t)plane->view.geometry.height;
	// a display the pointer is not on has nothing to do
	bool show = plane->fb && !compositor_holds_picture() && plane->at_x + w > 0 && plane->at_y + h > 0 &&
	            plane->at_x < (int32_t)mode->width && plane->at_y < (int32_t)mode->height;
	const struct { enum plane_property property; uint64_t value; } values[] = {
	    { PLANE_FB_ID, show ? plane->fb : 0 },
	    { PLANE_CRTC_ID, show ? plane->screen->crtc : 0 },
	    { PLANE_CRTC_X, (uint64_t)(int64_t)plane->at_x }, { PLANE_CRTC_Y, (uint64_t)(int64_t)plane->at_y },
	    { PLANE_CRTC_W, w }, { PLANE_CRTC_H, h },
	    { PLANE_SRC_X, 0 }, { PLANE_SRC_Y, 0 },
	    { PLANE_SRC_W, (uint64_t)w << 16 }, { PLANE_SRC_H, (uint64_t)h << 16 },
	};

	if (!plane->dirty)
		return false;
	plane->dirty = false;
	if (!show && !plane->shown)
		return false;
	plane->shown = show;
	for (size_t i = 0; i < (show ? ARRAY_LENGTH(values) : 2); i++)
		drmModeAtomicAddProperty(request, plane->id, plane->properties[values[i].property], values[i].value);
	return true;
}

static int
attach(struct view *view, struct wld_buffer *buffer)
{
	struct plane *plane = wl_container_of(view, plane, view);

	union wld_object object = { .u32 = 0 };
	uint32_t fb = plane->legacy ? 0 : drm_get_framebuffer(plane->card, buffer);

	if (plane->legacy && buffer && !wld_export(buffer, WLD_DRM_OBJECT_HANDLE, &object)) {
		ERROR("Could not get the cursor's buffer handle\n");
		object.u32 = 0;
	}

	mouse_lock();
	plane->fb = fb;
	plane->handle = object.u32;
	plane->changed = plane->redraw = true;
	view_set_size_from_buffer(view, buffer);
	mouse_unlock();
	return 0;
}

static bool
move(struct view *view, int32_t x, int32_t y)
{
	view_set_position(view, x, y);
	return true;
}

static const struct view_impl view_impl = {
    .update = update,
    .attach = attach,
    .move = move,
};

static enum plane_property
find_prop(const char *name)
{
	static const char property_names[][16] = {
	    [PLANE_TYPE] = "type",       [PLANE_FB_ID] = "FB_ID",
	    [PLANE_IN_FENCE_FD] = "IN_FENCE_FD",
	    [PLANE_CRTC_ID] = "CRTC_ID", [PLANE_CRTC_X] = "CRTC_X",
	    [PLANE_CRTC_Y] = "CRTC_Y",   [PLANE_CRTC_W] = "CRTC_W",
	    [PLANE_CRTC_H] = "CRTC_H",   [PLANE_SRC_X] = "SRC_X",
	    [PLANE_SRC_Y] = "SRC_Y",     [PLANE_SRC_W] = "SRC_W",
	    [PLANE_SRC_H] = "SRC_H",
	};
	size_t i;

	for (i = 0; i < ARRAY_LENGTH(property_names); ++i) {
		if (strcmp(name, property_names[i]) == 0) {
			return i;
		}
	}
	return -1;
}

static void
handle_swc_event(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct plane *plane = wl_container_of(listener, plane, swc_listener);

	switch (event->type) {
	case SWC_EVENT_ACTIVATED:
		mouse_lock();
		plane->changed = plane->redraw = true;
		mouse_unlock();
		update(&plane->view);
		break;
	}
}

struct plane *
plane_new(struct drm_card *card, uint32_t id)
{
	struct plane *plane;
	uint32_t i;
	drmModeObjectProperties *props;
	drmModePropertyRes *prop;
	drmModePlane *drm_plane;

	plane = calloc(1, sizeof(*plane));
	if (!plane) {
		goto error0;
	}
	drm_plane = drmModeGetPlane(card->fd, id);
	if (!drm_plane) {
		goto error1;
	}
	plane->id = id;
	plane->card = card;
	plane->fb = 0;
	plane->screen = NULL;
	plane->possible_crtcs = drm_plane->possible_crtcs;
	drmModeFreePlane(drm_plane);
	wl_list_init(&plane->link);
	wl_list_init(&plane->mouse_link);
	plane->type = -1;
	props = drmModeObjectGetProperties(card->fd, id, DRM_MODE_OBJECT_PLANE);
	for (i = 0; i < props->count_props; ++i, drmModeFreeProperty(prop)) {
		prop = drmModeGetProperty(card->fd, props->props[i]);
		if (prop && (int)find_prop(prop->name) >= 0)
			plane->properties[find_prop(prop->name)] = prop->prop_id;
		if (prop && find_prop(prop->name) == PLANE_TYPE) {
			plane->type = props->prop_values[i];
		}
	}
	plane->swc_listener.notify = &handle_swc_event;
	wl_signal_add(&swc.event_signal, &plane->swc_listener);
	view_initialize(&plane->view, &view_impl);
	return plane;

error1:
	free(plane);
error0:
	return NULL;
}

struct plane *
plane_new_legacy(struct drm_card *card, uint32_t crtc, int crtc_index)
{
	struct plane *plane;

	// ENXIO: the driver has no cursor. Others, such as another session being in front, pass
	if (drmModeSetCursor(card->fd, crtc, 0, 0, 0) == -ENXIO || !(plane = calloc(1, sizeof(*plane))))
		return NULL;
	plane->card = card;
	plane->legacy = plane->redraw = true;
	plane->type = DRM_PLANE_TYPE_CURSOR;
	plane->possible_crtcs = 1u << crtc_index;
	wl_list_init(&plane->link);
	wl_list_init(&plane->mouse_link);
	plane->swc_listener.notify = &handle_swc_event;
	wl_signal_add(&swc.event_signal, &plane->swc_listener);
	view_initialize(&plane->view, &view_impl);
	return plane;
}

void
plane_hide(struct plane *plane, uint32_t crtc)
{
	if (plane->legacy) {
		drmModeSetCursor(plane->card->fd, crtc, 0, 0, 0);
		plane->redraw = true;
	} else {
		drmModeSetPlane(plane->card->fd, plane->id, crtc, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
	}
}

void
plane_destroy(struct plane *plane)
{
	wl_list_remove(&plane->swc_listener.link);
	mouse_lock();
	wl_list_remove(&plane->mouse_link);
	wl_list_remove(&plane->link);
	mouse_unlock();
	view_finalize(&plane->view);
	if (plane->own)
		wld_buffer_unreference(plane->own);
	free(plane->pixels);
	free(plane);
}
