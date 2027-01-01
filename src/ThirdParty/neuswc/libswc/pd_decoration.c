/*
 * pd_decoration.c - title strips for windows that asked for server side
 * decorations, drawn by a client (the decorator) with AppKit's own frame code.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include "pd_decoration.h"
#include "app_displays.h"
#include "compositor.h"
#include "event.h"
#include "fractional_scale.h"
#include "input.h"
#include "internal.h"
#include "keyboard.h"
#include "pointer.h"
#include "screen.h"
#include "seat.h"
#include "surface.h"
#include "util.h"
#include "view.h"
#include "wayland_buffer.h"
#include "window.h"
#include "window_snap.h"

#include "pd-decoration-v1-server-protocol.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-server.h>
#include <wld/wld.h>

static struct {
	struct wl_global *global;
	struct wl_resource *decorator;
	struct wl_list windows;
	uint32_t next_id, strip_height;
	// the window whose press is still to be told, 0 is none
	uint32_t pressed;
	struct wl_listener focus_listener;
	bool focus_listening;
	struct wl_event_source *change_timer;
	bool change_scheduled;
} deco;

// a frame at 60 Hz, a program can change its title far more often than the decorator can draw it
#define CHANGE_INTERVAL_MS 16

// the window of the last press on a strip, for double clicks
static struct window *last_window;

// whether the decorator that is there hears of this window
static bool
mapped(struct window *window)
{
	return window->frame.listed && window->has_buffer && (window->view->visible || window->minimized) &&
	       (window->frame.wanted || wl_resource_get_version(deco.decorator) >= 2);
}

// an open file nobody else can reach, with the pixels in it
static int
icon_file(struct window *window)
{
	char name[] = "/tmp/swc-icon-XXXXXX";
	const char *data = (const char *)window->icon.data;
	size_t size = (size_t)window->icon.width * window->icon.height * 4;
	int fd = mkstemp(name);

	if (fd < 0)
		return -1;
	unlink(name);
	while (size > 0) {
		ssize_t length = write(fd, data, size);

		if (length <= 0) {
			close(fd);
			return -1;
		}
		data += length;
		size -= (size_t)length;
	}
	return fd;
}

static void
send_icon(struct window *window)
{
	int fd;

	if (!window->icon.data || wl_resource_get_version(deco.decorator) < 2 || (fd = icon_file(window)) < 0)
		return;
	pd_decorator_v1_send_icon(deco.decorator, window->frame.id, fd, window->icon.width, window->icon.height);
	close(fd);
}

static bool
framed(struct window *window)
{
	return window->frame.wanted && window->mode != WINDOW_MODE_FULLSCREEN;
}

static uint32_t
strip_scale(struct window *window)
{
	struct screen *screen;
	float scale = fractional_scale_of(window->view);

	if (scale == 0 && !wl_list_empty(&swc.screens)) {
		screen = wl_container_of(swc.screens.next, screen, link);
		scale = screen->scale;
	}
	return scale > 1 ? (uint32_t)ceilf(scale - 0.001f) : 1;
}

static void
send_state(struct window *window)
{
	struct compositor_view *focus = swc.seat->keyboard->focus.view;

	window->frame.changed = false;
	if (!deco.decorator || !mapped(window))
		return;
	window->frame.told = get_time();
	pd_decorator_v1_send_title(deco.decorator, window->frame.id, window->base.title ? window->base.title : "");
	pd_decorator_v1_send_width(deco.decorator, window->frame.id, window->view->base.geometry.width);
	pd_decorator_v1_send_active(deco.decorator, window->frame.id, focus == window->view);
	if (wl_resource_get_version(deco.decorator) >= 2) {
		pd_decorator_v1_send_app(deco.decorator, window->frame.id, window->base.app_id ? window->base.app_id : "",
		                         window->pid ? window->pid : swc_window_get_pid(&window->base));
		pd_decorator_v1_send_framed(deco.decorator, window->frame.id, framed(window));
		pd_decorator_v1_send_hidden(deco.decorator, window->frame.id, window->minimized);
	}
	if (wl_resource_get_version(deco.decorator) >= 3)
		pd_decorator_v1_send_scale(deco.decorator, window->frame.id, strip_scale(window));
	pd_decorator_v1_send_done(deco.decorator, window->frame.id);
}

static struct window *
window_for_id(uint32_t id)
{
	struct window *window;

	wl_list_for_each(window, &deco.windows, frame.link) {
		if (window->frame.id == id)
			return window;
	}
	return NULL;
}

// once the press has done its work: one on the minimize button leaves no window to speak for
static void
send_pressed(void *data)
{
	struct window *window = window_for_id(deco.pressed);

	(void)data;
	deco.pressed = 0;
	if (deco.decorator && wl_resource_get_version(deco.decorator) >= 2 && window && mapped(window) && !window->minimized)
		pd_decorator_v1_send_pressed(deco.decorator, window->frame.id);
}

void
pd_decoration_window_pressed(struct window *window)
{
	if (!deco.decorator || !mapped(window) || wl_resource_get_version(deco.decorator) < 2)
		return;
	if (!deco.pressed)
		wl_event_loop_add_idle(swc.event_loop, send_pressed, NULL);
	deco.pressed = window->frame.id;
}

static void
send_window(struct window *window)
{
	if (!deco.decorator || !mapped(window))
		return;
	pd_decorator_v1_send_window(deco.decorator, window->frame.id);
	send_icon(window);
	send_state(window);
}

// the strip goes away with the decorator, the window keeps working without one
static void
drop_strip(struct window *window)
{
	window->frame.height = 0;
	window->frame.scale = 0;
	compositor_view_set_decor(window->view, NULL);
}

void
pd_decoration_window_fullscreen(struct window *window)
{
	if (!window->frame.listed)
		return;
	// the decorator draws the strip again when it hears that the window is framed again
	if (window->mode == WINDOW_MODE_FULLSCREEN)
		drop_strip(window);
	send_state(window);
}

static void
handle_focus(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct input_focus_event_data *focus = event->data;

	if (event->type != INPUT_FOCUS_EVENT_CHANGED)
		return;
	if (focus->old && focus->old->window && focus->old->window->frame.listed)
		send_state(focus->old->window);
	if (focus->new && focus->new->window && focus->new->window->frame.listed)
		send_state(focus->new->window);
}

// all of the usable area below the bars, with the strip inside it
void
pd_decoration_fill(struct window *window, struct screen *screen)
{
	struct swc_rectangle full = screen->base.usable_geometry;
	uint32_t strip = window->frame.wanted ? pd_decoration_strip_height() : 0;

	full.y += strip;
	full.height -= strip;
	swc_window_set_geometry(&window->base, &full);
}

// the screen the window is on, or on its way to while its program still draws the new size
static struct screen *
next_screen(struct window *window)
{
	struct swc_rectangle place = { window->move.x, window->move.y, window->configure.width, window->configure.height };
	struct screen *screen = window->move.pending ? screen_around(&place) : NULL;

	return screen ? screen : window_screen(window);
}

// a window that is not on screen yet is pushed down so its strip clears the bars
static void
keep_strip_visible(struct window *window)
{
	struct swc_rectangle *geom = &window->view->base.geometry;
	struct screen *screen;

	if (!(screen = next_screen(window)))
		return;
	// maximized before it had a strip: that belongs inside the same area
	if (window->frame.zoomed && window->mode == WINDOW_MODE_TILED) {
		pd_decoration_fill(window, screen);
		return;
	}
	if (geom->y - (int32_t)window->frame.height < screen->base.usable_geometry.y)
		view_move(&window->view->base, geom->x, screen->base.usable_geometry.y + (int32_t)window->frame.height);
}

static void
set_frame(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *buffer_resource,
          uint32_t height, uint32_t button_y, uint32_t button_size, uint32_t close_x, uint32_t mini_x, uint32_t zoom_x)
{
	struct window *window = window_for_id(id);
	struct wld_buffer *buffer = wayland_buffer_get(buffer_resource);
	struct swc_decor_parts parts;
	struct swc_decor decor;
	uint32_t scale = window && window->frame.scale ? window->frame.scale : 1;

	if (resource != deco.decorator || !window || !framed(window) || !buffer || !height || buffer->format != WLD_FORMAT_ARGB8888 ||
	    buffer->height / scale < height || !wld_map(buffer)) {
		wl_buffer_send_release(buffer_resource);
		return;
	}

	// the strip is the top left part, as wide as the window, the decor copies the pixels
	memset(&parts, 0, sizeof(parts));
	memset(&decor, 0, sizeof(decor));
	parts.top_left.width = buffer->width;
	parts.top_left.height = height * scale;
	parts.top_left.scale = scale;
	parts.top_left.stride = buffer->pitch;
	parts.top_left.data = buffer->map;
	decor.top = height;
	decor.parts = &parts;
	compositor_view_set_decor(window->view, &decor);
	wld_unmap(buffer);
	wl_buffer_send_release(buffer_resource);

	deco.strip_height = height;
	window->frame.height = height;
	window->frame.button_y = button_y;
	window->frame.button_size = button_size;
	window->frame.close_x = close_x;
	window->frame.mini_x = mini_x;
	window->frame.zoom_x = zoom_x;
	keep_strip_visible(window);
}

static void
set_scale(struct wl_client *client, struct wl_resource *resource, uint32_t id, uint32_t scale)
{
	struct window *window = resource == deco.decorator ? window_for_id(id) : NULL;

	if (window && scale >= 1 && scale <= 8)
		window->frame.scale = scale;
}

static void
destroy_decorator(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void
activate(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct window *window = resource == deco.decorator ? window_for_id(id) : NULL;

	if (window)
		window_activate(window);
}

static void
close_window(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct window *window = resource == deco.decorator ? window_for_id(id) : NULL;

	if (window)
		swc_window_close(&window->base);
}

static void
minimize(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct window *window = resource == deco.decorator ? window_for_id(id) : NULL;

	if (window)
		window_set_minimized(window, true);
}

static void
toggle_zoom(struct window *window);

static void
zoom(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct window *window = resource == deco.decorator ? window_for_id(id) : NULL;

	if (window && window->mode != WINDOW_MODE_FULLSCREEN)
		toggle_zoom(window);
}

static const struct pd_decorator_v1_interface decorator_impl = {
    .destroy = destroy_decorator,
    .set_frame = set_frame,
    .activate = activate,
    .close = close_window,
    .minimize = minimize,
    .zoom = zoom,
    .set_scale = set_scale,
};

void
pd_decoration_surface_scaled(struct surface *surface)
{
	struct compositor_view *view = surface->view ? compositor_view(surface->view) : NULL;
	struct window *window = view ? view->window : NULL;

	if (window && window->frame.listed)
		pd_decoration_window_changed(window);
}

void
pd_decoration_scales_changed(void)
{
	struct window *window;

	// not there yet while the saved scales are set
	if (!deco.global)
		return;
	wl_list_for_each(window, &deco.windows, frame.link)
		pd_decoration_window_changed(window);
}

static void
decorator_gone(struct wl_resource *resource)
{
	struct window *window;

	if (resource != deco.decorator)
		return;
	deco.decorator = NULL;
	wl_list_for_each(window, &deco.windows, frame.link)
		drop_strip(window);
}

static void
bind_decorator(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource;
	struct window *window;

	resource = wl_resource_create(client, &pd_decorator_v1_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &decorator_impl, NULL, &decorator_gone);
	// one decorator at a time, a second one is inert
	if (deco.decorator)
		return;
	deco.decorator = resource;
	if (!deco.focus_listening && swc.seat && swc.seat->keyboard) {
		deco.focus_listener.notify = &handle_focus;
		wl_signal_add(&swc.seat->keyboard->focus.event_signal, &deco.focus_listener);
		deco.focus_listening = true;
	}
	// windows that were up before the decorator started
	wl_list_for_each(window, &deco.windows, frame.link)
		send_window(window);
}

static int
send_changes(void *data)
{
	struct window *window;

	(void)data;
	deco.change_scheduled = false;
	wl_list_for_each(window, &deco.windows, frame.link) {
		if (window->frame.changed)
			send_state(window);
	}
	return 0;
}

struct wl_global *
pd_decoration_create(struct wl_display *display)
{
	wl_list_init(&deco.windows);
	deco.change_timer = wl_event_loop_add_timer(swc.event_loop, send_changes, NULL);
	deco.global = wl_global_create(display, &pd_decorator_v1_interface, 3, NULL, &bind_decorator);
	return deco.global;
}

static void
list(struct window *window, bool wanted)
{
	bool known = window->frame.listed;

	if (known && window->frame.wanted == wanted)
		return;
	window->frame.wanted = wanted;
	if (known) {
		if (!wanted)
			drop_strip(window);
		send_state(window);
		return;
	}
	window->frame.listed = true;
	window->frame.changed = false;
	window->frame.told = 0;
	window->frame.id = ++deco.next_id;
	wl_list_insert(&deco.windows, &window->frame.link);
	send_window(window);
}

void
pd_decoration_window_wanted(struct window *window)
{
	list(window, true);
}

void
pd_decoration_window_listed(struct window *window)
{
	list(window, false);
}

void
pd_decoration_window_icon(struct window *window)
{
	if (deco.decorator && mapped(window))
		send_icon(window);
}

uint32_t
pd_decoration_strip_height(void)
{
	// the first strip has not come yet, 28 is what AppKit's title bars have
	return !deco.decorator ? 0 : deco.strip_height ? deco.strip_height : 28;
}

void
pd_decoration_window_mapped(struct window *window)
{
	if (window->frame.listed)
		send_window(window);
}

void
pd_decoration_window_unmapped(struct window *window)
{
	if (!window->frame.listed || !deco.decorator)
		return;
	pd_decorator_v1_send_removed(deco.decorator, window->frame.id);
}

void
pd_decoration_window_changed(struct window *window)
{
	if (!window->frame.listed)
		return;
	if (!deco.change_timer || get_time() - window->frame.told >= CHANGE_INTERVAL_MS) {
		send_state(window);
		return;
	}
	window->frame.changed = true;
	if (!deco.change_scheduled) {
		deco.change_scheduled = true;
		wl_event_source_timer_update(deco.change_timer, CHANGE_INTERVAL_MS);
	}
}

void
pd_decoration_window_destroyed(struct window *window)
{
	if (!window->frame.listed)
		return;
	if (deco.decorator)
		pd_decorator_v1_send_removed(deco.decorator, window->frame.id);
	wl_list_remove(&window->frame.link);
	window->frame.wanted = false;
	window->frame.listed = false;
	if (last_window == window)
		last_window = NULL;
}

static bool
in_square(int32_t x, int32_t y, uint32_t left, uint32_t top, uint32_t size)
{
	return x >= (int32_t)left && x < (int32_t)(left + size) && y >= (int32_t)top && y < (int32_t)(top + size);
}

// a press that lands next to a button is meant for it too: up to half way to the next one, and as far above and below
static bool
on_button(struct window *window, int32_t x, int32_t y, uint32_t left)
{
	uint32_t size = window->frame.button_size, pitch = window->frame.mini_x - window->frame.close_x;
	// a theme may leave one out, or put them elsewhere
	int32_t around = pitch > size && pitch <= 3 * size ? (int32_t)(pitch - size) / 2 : 0;

	return size && left < window->view->base.geometry.width &&
	       in_square(x + around, y + around, left, window->frame.button_y, size + 2 * (uint32_t)around);
}

// zoom fills the usable area below the bars with the strip inside it, again goes back
static void
toggle_zoom(struct window *window)
{
	struct swc_rectangle *geom = &window->view->base.geometry, *back = &window->frame.unzoomed;
	struct screen *screen = app_display_or_own(window), *was;

	if (!screen)
		return;
	if (window->frame.zoomed && window->mode == WINDOW_MODE_TILED) {
		window->frame.zoomed = false;
		// it stays on the screen it is on now
		if ((was = screen_around(back)) != screen)
			move_between_screens(back, was, screen);
		swc_window_set_stacked(&window->base);
		swc_window_set_geometry(&window->base, back);
		return;
	}
	// dragged away while it was zoomed: it fills the screen it is on now, and still knows its old size
	if (window->frame.zoomed) {
		back->x = geom->x;
		back->y = geom->y;
		move_between_screens(back, NULL, screen);
	} else {
		*back = *geom;
	}
	window->frame.zoomed = true;
	// the window manager would center one that is not on the screen yet, and most of it was past the edge
	window->base.placed = true;
	swc_window_set_tiled(&window->base);
	pd_decoration_fill(window, screen);
}

void
pd_decoration_set_zoomed(struct window *window, bool zoomed)
{
	// moving a zoomed window by its strip ends the zoom without a word
	if ((window->frame.zoomed && window->mode == WINDOW_MODE_TILED) == zoomed)
		return;
	toggle_zoom(window);
}

// a second press on the same strip, close by and soon after the first, zooms as a title bar double click does
// the decorator does not pass AppleActionOnDoubleClick on, so the strip always takes the default action
static bool
double_click(struct window *window, int32_t x, int32_t y)
{
	static uint32_t last_time;
	static int32_t last_x, last_y;
	uint32_t now = get_time();
	bool twice = last_window == window && now - last_time < 500 && abs(x - last_x) <= 4 && abs(y - last_y) <= 4;

	// a third press starts a new pair
	last_window = twice ? NULL : window;
	last_time = now;
	last_x = x;
	last_y = y;
	return twice;
}

void
pd_decoration_button(struct window *window, struct button *button, int32_t x, int32_t y, bool focused)
{
	const struct swc_rectangle *geom = &window->view->base.geometry;
	int32_t sx = x - geom->x, sy = y - (geom->y - (int32_t)window->frame.height);
	bool closes = on_button(window, sx, sy, window->frame.close_x), minimizes = on_button(window, sx, sy, window->frame.mini_x),
	     zooms = on_button(window, sx, sy, window->frame.zoom_x);

	// the buttons are grey then. The press brought the window to the front, the next one is for the button
	if (!focused && (closes || minimizes || zooms))
		return;
	if (closes)
		swc_window_close(&window->base);
	else if (minimizes)
		window_set_minimized(window, true);
	else if (zooms)
		toggle_zoom(window);
	else if (double_click(window, x, y))
		toggle_zoom(window);
	else
		window_begin_move(window, button);
}
