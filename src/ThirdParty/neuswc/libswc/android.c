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
#include "keyboard.h"
#include "screen.h"
#include "seat.h"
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
	bool known = surface->has_window_geometry, asked = false;

	// what is left of or above the display Waydroid never takes out of the region again (it subtracts from 0, 0 on), so a window
	// that was at the edge once would reach there for good. Without it one at the edge starts at 0, see tell
	pixman_region32_intersect_rect(&surface->state.input, &surface->state.input, 0, 0, INT32_MAX, INT32_MAX);
	box = pixman_region32_extents(&surface->state.input);
	x = box->x1 ? box->x1 + OUTSET : 0;
	y = (box->y1 ? box->y1 + OUTSET : 0) + CAPTION;
	width = box->x2 - OUTSET - x;
	height = box->y2 - OUTSET - y;
	// At the edge of the display the region ends with it, so it says the size only roughly. What was asked for is exact
	if (surface->cut_full && abs(width - surface->cut_width) <= OUTSET && abs(height + CAPTION - surface->cut_height) <= OUTSET + CAPTION) {
		x = y = 0;
		width = surface->cut_width;
		height = surface->cut_height;
		asked = true;
	} else if (!surface->cut_full && surface->cut_width && abs(width - surface->cut_width) <= OUTSET && abs(height - surface->cut_height) <= OUTSET) {
		width = surface->cut_width;
		height = surface->cut_height;
		asked = true;
	}
	// nothing in it for a moment, or not yet
	if (width <= 0 || height <= 0)
		return false;
	if (known && x == surface->window_x && y == surface->window_y && width == surface->window_width && height == surface->window_height) {
		// the edges belong to the title bar's side, which resizes the window
		pixman_region32_intersect_rect(&surface->state.input, &surface->state.input, x, y, (uint32_t)width, (uint32_t)height);
		return false;
	}
	// a program may take long to draw a new size, and that is no menu
	if (known && !asked && (int32_t)(get_time() - surface->cut_until) > 0 && x <= surface->window_x && y <= surface->window_y &&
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

	// over a whole display the line of the title bar is part of it
	if (window->mode != WINDOW_MODE_FULLSCREEN)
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
	window->view->surface->cut_width = (int32_t)width;
	window->view->surface->cut_height = (int32_t)height;
	window->view->surface->cut_full = window->mode == WINDOW_MODE_FULLSCREEN;
	tell(window, width, height);
	android_moved(window);
}

// The Play Store lays itself out for a tablet when it is wide enough, and would open as narrow as a phone
#define STORE "waydroid.com.android.vending"
#define STORE_WIDTH 1280
#define STORE_HEIGHT 840

bool
android_opened(struct window *window)
{
	struct screen *screen;
	struct swc_rectangle to;

	// Made anew for another size, it first reaches over the whole display. It gets the size again that it was made for
	if (window->android.back) {
		window->android.back = false;
		android_resize(window, window->android.width, window->android.height);
		return true;
	}
	if (strcmp(window->base.app_id, STORE) != 0 || window->mode != WINDOW_MODE_STACKED || !(screen = window_screen(window)))
		return false;
	to = screen->base.usable_geometry;
	to.width = MIN(STORE_WIDTH, to.width * 9 / 10);
	to.height = MIN(STORE_HEIGHT, to.height * 85 / 100);
	to.x += (int32_t)(screen->base.usable_geometry.width - to.width) / 2;
	to.y += (int32_t)(screen->base.usable_geometry.height - to.height) / 2;
	swc_window_set_geometry(&window->base, &to);
	return true;
}

#define AGAIN_MS 5000

static struct wl_client *waydroid;

static void
waydroid_gone(struct wl_listener *listener, void *data)
{
	waydroid = NULL;
}

static struct wl_listener waydroid_listener = { .notify = &waydroid_gone };

bool
android_client(struct wl_client *client, bool named)
{
	char path[64], line[512];
	pid_t pid;
	FILE *file;

	if (client == waydroid)
		return true;
	if (!named) {
		wl_client_get_credentials(client, &pid, NULL, NULL);
		snprintf(path, sizeof(path), "/proc/%d/cgroup", (int)pid);
		if (!(file = fopen(path, "re")))
			return false;
		while (!named && fgets(line, sizeof(line), file))
			named = strstr(line, "lxc.payload.waydroid") != NULL;
		fclose(file);
		if (!named)
			return false;
	}
	if (waydroid)
		wl_list_remove(&waydroid_listener.link);
	waydroid = client;
	wl_client_add_destroy_listener(client, &waydroid_listener);
	return true;
}

// one of the views there are, or none
static struct compositor_view *
still(const struct compositor_view *gone)
{
	struct compositor_view *view;

	wl_list_for_each(view, compositor_views(), link)
		if (view == gone)
			return view;
	return NULL;
}

void
android_behind(struct window *window)
{
	struct compositor_view *front = still(window->android.front), *typed = still(window->android.typed);

	window->android.front = window->android.typed = NULL;
	// nobody asked for it to come out of the Dock either
	if (window->android.small) {
		window->android.small = window->android.waits = false;
		window->base.no_focus = false;
		window_set_minimized(window, true);
		return;
	}
	if (window->android.waits) {
		window->android.waits = false;
		window->base.no_focus = false;
		if (!typed && window->handler->entered)
			window->handler->entered(window->handler_data);
	}
	if (front && front != window->view)
		compositor_view_restack(window->view, front, false);
}

static struct {
	char app_id[256];
	struct swc_rectangle at, unzoomed, before;
	bool zoomed, small;
	unsigned mode, mode_before;
	// the window in front of it and the one with the keyboard, only to be compared, as they may be gone. None when it was itself
	struct compositor_view *front, *typed;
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
	// the size it was going to have, not the one it still had
	if (window->android.width && window->android.height) {
		left[slot].at.width = window->android.width;
		left[slot].at.height = window->android.height;
	}
	left[slot].front = NULL;
	left[slot].typed = swc.seat->keyboard->focus.view == window->view ? NULL : swc.seat->keyboard->focus.view;
	if (swc.seat->keyboard->focus.view != window->view)
		for (struct wl_list *l = window->view->link.prev; l != compositor_views() && !left[slot].front; l = l->prev) {
			struct compositor_view *view = wl_container_of(l, view, link);

			if (view->window && view->visible && view->stack_layer == window->view->stack_layer)
				left[slot].front = view;
		}
	left[slot].mode = window->mode;
	left[slot].mode_before = window->prev.mode;
	left[slot].before = window->prev.geom;
	left[slot].zoomed = window->frame.zoomed && window->mode == WINDOW_MODE_TILED;
	left[slot].unzoomed = window->frame.unzoomed;
	// also one that went again before its first picture
	left[slot].small = window->minimized || window->android.small;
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
		window->android.back = true;
		window->android.small = left[i].small;
		window->android.front = left[i].front;
		window->android.typed = left[i].typed;
		window->android.width = left[i].at.width;
		window->android.height = left[i].at.height;
		if (left[i].mode == WINDOW_MODE_FULLSCREEN) {
			window->mode = WINDOW_MODE_FULLSCREEN;
			window->prev.mode = left[i].mode_before;
			window->prev.geom = left[i].before;
			compositor_apply_window_style(window->view);
		}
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
