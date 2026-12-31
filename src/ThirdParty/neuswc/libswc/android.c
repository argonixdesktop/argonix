// android.c - the windows of Android programs
// SPDX-License-Identifier: MIT
//
// Android, as Waydroid runs it, draws every program into a surface as large as the display, clear all around the program's own
// window. Here the window is only that part, so it has a title bar, a shadow and corners like every other, goes to another display
// and is moved with nothing asked of Android. How large it is Android has to be told, which the service argonix-android does: one
// datagram "place PROGRAM WIDTH HEIGHT X Y" for each, x and y on the display. It hears of the place too, once the window rests.
// Android decides by it which of its windows is under the pointer.

#include "android.h"
#include "compositor.h"
#include "internal.h"
#include "screen.h"
#include "surface.h"
#include "util.h"
#include "view.h"
#include "window.h"
#include "window_snap.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define PREFIX "waydroid."
// the pointer is taken this far outside of the window too
#define OUTSET 15
// a title bar of its own Android insists on, argonix-android makes it this high. It is left out here, a click must not reach its buttons
#define CAPTION 1
// how long a new size may take to arrive. Later a larger picture is a menu that reaches out of the window
#define ASKED_MS 1500
#define REST_MS 120

static struct wl_event_source *resting;

bool
android_app(const char *app_id)
{
	return app_id && strncmp(app_id, PREFIX, sizeof(PREFIX) - 1) == 0;
}

bool
android_itself(const char *app_id)
{
	return app_id && strcmp(app_id, "Waydroid") == 0;
}

bool
android_keyboard(const char *app_id)
{
	return app_id && strcmp(app_id, PREFIX "InputMethod") == 0;
}

void
android_display(int32_t *width, int32_t *height)
{
	struct screen *screen;

	*width = *height = 0;
	wl_list_for_each(screen, &swc.screens, link)
	{
		*width = MAX(*width, (int32_t)screen->base.geometry.width);
		*height = MAX(*height, (int32_t)screen->base.geometry.height);
	}
}

bool
android_cut(struct surface *surface)
{
	const pixman_box32_t *box;
	int32_t x, y, width, height;
	bool known = surface->has_window_geometry;

	// what is left of or above the display Waydroid never takes out of the region again (it subtracts from 0, 0 on), so a window
	// that was at the edge once would reach there for good. Without it one at the edge starts at 0, see tell
	pixman_region32_intersect_rect(&surface->state.input, &surface->state.input, 0, 0, INT32_MAX, INT32_MAX);
	box = pixman_region32_extents(&surface->state.input);
	x = box->x1 ? box->x1 + OUTSET : 0;
	y = (box->y1 ? box->y1 + OUTSET : 0) + CAPTION;
	width = box->x2 - OUTSET - x;
	height = box->y2 - OUTSET - y;
	// nothing in it for a moment, or not yet
	if (width <= 0 || height <= 0)
		return false;
	if (known && x == surface->window_x && y == surface->window_y && width == surface->window_width && height == surface->window_height) {
		// the edges belong to the title bar's side, which resizes the window
		pixman_region32_intersect_rect(&surface->state.input, &surface->state.input, x, y, (uint32_t)width, (uint32_t)height);
		return false;
	}
	if (known && (int32_t)(get_time() - surface->cut_until) > 0 && x <= surface->window_x && y <= surface->window_y &&
	    x + width >= surface->window_x + surface->window_width && y + height >= surface->window_y + surface->window_height)
		return false;
	if (!known)
		surface->cut_until = get_time() + ASKED_MS;
	surface->has_window_geometry = true;
	surface->window_x = x;
	surface->window_y = y;
	surface->window_width = width;
	surface->window_height = height;
	pixman_region32_intersect_rect(&surface->state.input, &surface->state.input, x, y, (uint32_t)width, (uint32_t)height);
	return true;
}

static void
tell(struct window *window, uint32_t width, uint32_t height)
{
	static int fd = -1;
	const struct swc_rectangle *geom = &window->view->base.geometry;
	struct sockaddr_un to = { .sun_family = AF_UNIX };
	struct screen *screen = window_screen(window);
	const char *path = getenv("ARGONIX_ANDROID_SOCKET");
	char text[320];
	int length;

	height += CAPTION;
	if (!screen || !android_app(window->base.app_id))
		return;
	if (fd < 0 && (fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0)) < 0)
		return;
	snprintf(to.sun_path, sizeof(to.sun_path), "%s", path ? path : "/run/argonix-android/windows");
	// what is past the edge of its display Android does not draw, here a window may hang over it
	int32_t x = geom->x - screen->base.geometry.x, y = geom->y - screen->base.geometry.y - CAPTION;
	x = MAX(MIN(x, (int32_t)screen->base.geometry.width - (int32_t)width), 0);
	y = MAX(MIN(y, (int32_t)screen->base.geometry.height - (int32_t)height), 0);
	// so close to the edge android_cut could not tell where it is
	x = x <= OUTSET ? 0 : x;
	y = y <= OUTSET ? 0 : y;
	length = snprintf(text, sizeof(text), "place %s %u %u %d %d", window->base.app_id + sizeof(PREFIX) - 1, width, height,
	                  x, y);
	if (length <= 0 || length >= (int)sizeof(text))
		return;
	// never waited for: a full or missing socket loses one size, the place at rest follows
	if (sendto(fd, text, (size_t)length, 0, (struct sockaddr *)&to, sizeof(to)) < 0 && getenv("SWC_INPUT_TRACE"))
		fprintf(stderr, "neuswc: \"%s\" does not reach Android: %s\n", text, strerror(errno));
}

static int
handle_rest(void *data)
{
	struct compositor_view *view;
	bool again = false;

	(void)data;
	wl_list_for_each(view, compositor_views(), link)
	{
		struct window *window = view->window;

		if (!window || !window->android.moved)
			continue;
		if (window->move.interaction.active || window->resize.interaction.active) {
			again = true;
			continue;
		}
		window->android.moved = false;
		if (view->base.buffer && !window->minimized) {
			window->view->surface->cut_until = get_time() + ASKED_MS;
			tell(window, window->android.width ? window->android.width : view->base.geometry.width,
			     window->android.height ? window->android.height : view->base.geometry.height);
		}
	}
	if (again)
		wl_event_source_timer_update(resting, REST_MS);
	return 0;
}

void
android_moved(struct window *window)
{
	window->android.moved = true;
	if (!resting)
		resting = wl_event_loop_add_timer(swc.event_loop, &handle_rest, NULL);
	if (resting)
		wl_event_source_timer_update(resting, REST_MS);
}

void
android_resize(struct window *window, uint32_t width, uint32_t height)
{
	if (!width || !height)
		return;
	window->android.width = width;
	window->android.height = height;
	window->view->surface->cut_until = get_time() + ASKED_MS;
	tell(window, width, height);
	android_moved(window);
}

#define AGAIN_MS 5000

static struct {
	char app_id[256];
	struct swc_rectangle at, unzoomed;
	bool zoomed;
	uint32_t time;
} left[8];

void
android_left(struct window *window)
{
	const struct swc_rectangle *g = &window->view->base.geometry;
	size_t slot = 0;

	if (!window->android.is || window->android.closed || !window->managed || !window->has_buffer ||
	    strlen(window->base.app_id) >= sizeof(left[0].app_id))
		return;
	for (size_t i = 1; i < ARRAY_LENGTH(left); i++)
		if ((int32_t)(left[i].time - left[slot].time) < 0)
			slot = i;
	strcpy(left[slot].app_id, window->base.app_id);
	left[slot].at = *g;
	if (window->move.pending) {
		left[slot].at.x = window->move.x;
		left[slot].at.y = window->move.y;
	}
	left[slot].zoomed = window->frame.zoomed && window->mode == WINDOW_MODE_TILED;
	left[slot].unzoomed = window->frame.unzoomed;
	left[slot].time = get_time();
}

void
android_back(struct window *window)
{
	for (size_t i = 0; i < ARRAY_LENGTH(left); i++) {
		if (strcmp(left[i].app_id, window->base.app_id) != 0 || get_time() - left[i].time > AGAIN_MS)
			continue;
		left[i].app_id[0] = '\0';
		window->base.placed = true;
		swc_window_set_position(&window->base, left[i].at.x, left[i].at.y);
		if (left[i].zoomed) {
			window->frame.zoomed = true;
			window->frame.unzoomed = left[i].unzoomed;
			window->mode = WINDOW_MODE_TILED;
		}
		return;
	}
}

void
android_drag(struct window *window, uint32_t width, uint32_t height)
{
	const struct swc_rectangle *g = &window->view->base.geometry;
	struct swc_rectangle all;

	window->android.dragged = true;
	window->android.to = (struct swc_rectangle){ g->x, g->y, width, height };
	if (window->resize.edges & SWC_WINDOW_EDGE_LEFT)
		window->android.to.x = window->resize.anchor_right - (int32_t)width;
	if (window->resize.edges & SWC_WINDOW_EDGE_TOP)
		window->android.to.y = window->resize.anchor_bottom - (int32_t)height;
	all = window->android.to;
	all.y -= (int32_t)window->frame.height;
	all.height += window->frame.height;
	compositor_preview_show(window->view, &all);
}

void
android_drop(struct window *window, bool apply)
{
	if (!window->android.dragged)
		return;
	window->android.dragged = false;
	compositor_preview_hide();
	if (apply)
		swc_window_set_geometry(&window->base, &window->android.to);
}
