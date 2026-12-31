// tablet.c - pd-tablet-v1: whether the computer is used without its keyboard, and the on-screen keyboard's keys
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "tablet.h"
#include "internal.h"
#include "accessibility.h"
#include "compositor.h"
#include "event.h"
#include "keyboard.h"
#include "output.h"
#include "screen.h"
#include "seat.h"
#include "session_lock.h"
#include "swc.h"
#include "util.h"
#include "view.h"
#include "window.h"
#ifdef ENABLE_DRM
#include "displays.h"
#endif

#include "pd-tablet-v1-server-protocol.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-server.h>

#define KEY_COUNT 256
// a touchpad that comes back after sleep or at the start takes a moment
#define SETTLE_MS 1500

static struct {
	struct wl_resource *helper;
	struct wl_event_source *settle;
	// a tablet, or a computer whose keyboard folds away or comes off. All others only have the keyboard, when it was turned on
	bool capable;
	bool has_switch, switched, detachable, on;
	int touchpads;
	bool down[KEY_COUNT];
	bool turned;
	int before;
	struct {
		struct compositor_view *keyboard, *moved;
		struct wl_listener keyboard_destroy, moved_destroy, focus;
		struct swc_rectangle from, to;
		bool slid;
	} room;
} tablet;

// a tablet has it when its keyboard is off and only then, whatever Settings says. Others have it when it was turned on. The
// login screen cannot know that, argon-login tells it
static bool
keyboard_wanted(void)
{
	if (tablet.capable)
		return tablet.on;
	return accessibility_has(ACCESSIBILITY_SCREEN_KEYBOARD) || getenv("ARGONIX_SCREEN_KEYBOARD") != NULL;
}

static void
send_state(void)
{
	if (tablet.helper)
		pd_tablet_v1_send_state(tablet.helper, keyboard_wanted(), tablet.on, session_locked());
}

void
tablet_wanted_changed(void)
{
	send_state();
}

static void
turn(int quarters)
{
#ifdef ENABLE_DRM
	struct display_setup setup;
	struct display_state *d;
	struct output *output;
	struct screen *screen;
	int wanted;

	if (wl_list_empty(&swc.screens) || (quarters == 0 && !tablet.turned))
		return;
	screen = screen_built_in();
	output = wl_container_of(screen->outputs.next, output, link);
	displays_current(&setup);
	if (!(d = displays_find(&setup, output)) || !d->on)
		return;
	if (!tablet.turned)
		tablet.before = d->transform;
	wanted = (tablet.before + quarters) & 3;
	tablet.turned = quarters != 0;
	if (d->transform == wanted)
		return;
	d->transform = wanted;
	if (!displays_apply(&setup))
		WARNING("The display does not turn\n");
#else
	(void)quarters;
#endif
}

static void
update(void)
{
	// a switch that was never moved may be missing. A detachable computer then has its keyboard while there is a touchpad
	bool on = tablet.has_switch ? tablet.switched : tablet.detachable && tablet.touchpads == 0;

	if (!tablet.capable || on == tablet.on)
		return;
	tablet.on = on;
	if (!on)
		turn(0);
	send_state();
}

static int
settled(void *data)
{
	(void)data;
	if (swc.active)
		update();
	else
		wl_event_source_timer_update(tablet.settle, SETTLE_MS);
	return 0;
}

static void
update_soon(void)
{
	if (tablet.settle)
		wl_event_source_timer_update(tablet.settle, SETTLE_MS);
}

void
tablet_has_switch(void)
{
	tablet.has_switch = true;
	update_soon();
}

void
tablet_switched(bool on)
{
	tablet.has_switch = true;
	tablet.switched = on;
	update();
}

void
tablet_touchpad(bool added)
{
	tablet.touchpads = MAX(tablet.touchpads + (added ? 1 : -1), 0);
	update_soon();
}

void
tablet_lock_changed(void)
{
	send_state();
}

bool
tablet_turned(int *transform)
{
	if (tablet.turned)
		*transform = tablet.before;
	return tablet.turned;
}

#pragma mark room for the keyboard

static void
forget_moved(void)
{
	if (tablet.room.moved)
		wl_list_remove(&tablet.room.moved_destroy.link);
	tablet.room.moved = NULL;
}

static void
moved_gone(struct wl_listener *listener, void *data)
{
	(void)listener, (void)data;
	forget_moved();
}

static void
put_back(void)
{
	struct compositor_view *view = tablet.room.moved;

	forget_moved();
	// where the person moved it meanwhile it stays
	if (view)
		view->slid = 0;
	if (!view || view->base.geometry.x != tablet.room.to.x || view->base.geometry.y != tablet.room.to.y)
		return;
	if (tablet.room.slid)
		view_move(&view->base, tablet.room.from.x, tablet.room.from.y);
	else if (view->window)
		swc_window_set_geometry(&view->window->base, &tablet.room.from);
}

// the display it is on
static struct screen *
keyboard_screen(void)
{
	const struct swc_rectangle *keys = &tablet.room.keyboard->base.geometry;
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link)
		if (rectangle_contains_point(&screen->base.geometry, keys->x + (int32_t)keys->width / 2, keys->y + (int32_t)keys->height / 2))
			return screen;
	return screen_built_in();
}

static void
make_room(void)
{
	struct compositor_view *view = swc.seat->keyboard->focus.view;
	const struct swc_rectangle *screen, *keys;
	struct swc_rectangle to;
	struct screen *on;
	int32_t top, bottom;
	bool slide;

	while (view && view->parent && view->parent != view)
		view = view->parent;
	if (tablet.room.moved && (view != tablet.room.moved || !tablet.room.keyboard))
		put_back();
	// the lock screen does it itself
	if (!tablet.room.keyboard || !view || view == tablet.room.moved || session_locked() || wl_list_empty(&swc.screens))
		return;
	to = view->base.geometry;
	on = keyboard_screen();
	screen = &on->base.geometry;
	keys = &tablet.room.keyboard->base.geometry;
	// what fills the screen slides up as it is: the login and lock screens have their password at the bottom
	slide = to.x == screen->x && to.y == screen->y && to.width >= screen->width && to.height >= screen->height;
	if (!slide && (!view->window || view->window->mode != WINDOW_MODE_STACKED))
		return;
	top = on->base.usable_geometry.y + (view->window ? (int32_t)view->window->frame.height : 0);
	bottom = screen->y + (int32_t)screen->height - (int32_t)keys->height;
	if (to.y + (int32_t)to.height <= bottom || !rectangle_overlap(&to, screen) || bottom - top < 100)
		return;
	tablet.room.from = to;
	tablet.room.slid = slide;
	if (slide) {
		to.y -= (int32_t)keys->height;
	} else {
		to.y = MAX(top, bottom - (int32_t)to.height);
		to.height = MIN(to.height, (uint32_t)(bottom - top));
	}
	tablet.room.to = to;
	tablet.room.moved = view;
	tablet.room.moved_destroy.notify = &moved_gone;
	wl_signal_add(&view->destroy_signal, &tablet.room.moved_destroy);
	if (slide) {
		view->slid = tablet.room.from.y - to.y;
		view_move(&view->base, to.x, to.y);
	} else {
		swc_window_set_geometry(&view->window->base, &to);
	}
}

static void
focus_changed(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct input_focus_event_data *change = event->data;

	(void)listener;
	// nobody has the keyboard for a moment while it goes from one window to the next, and during the lock screen
	if (event->type == INPUT_FOCUS_EVENT_CHANGED && change->new)
		make_room();
}

static void
keyboard_gone(struct wl_listener *listener, void *data)
{
	(void)listener, (void)data;
	tablet_keyboard_changed(tablet.room.keyboard, false);
}

void
tablet_keyboard_changed(struct compositor_view *keyboard, bool shown)
{
	if (tablet.room.keyboard && !shown) {
		wl_list_remove(&tablet.room.keyboard_destroy.link);
		tablet.room.keyboard = NULL;
	} else if (shown && !tablet.room.keyboard) {
		tablet.room.keyboard = keyboard;
		tablet.room.keyboard_destroy.notify = &keyboard_gone;
		wl_signal_add(&keyboard->destroy_signal, &tablet.room.keyboard_destroy);
	} else {
		return;
	}
	make_room();
	session_lock_make_room();
}

int32_t
tablet_keyboard_height(struct screen *screen)
{
	return tablet.room.keyboard && screen == keyboard_screen() ? (int32_t)tablet.room.keyboard->base.geometry.height : 0;
}

bool
tablet_is_helper(const struct wl_client *client)
{
	char own[PATH_MAX], its[PATH_MAX], path[64], *name;
	ssize_t n, m;
	pid_t pid;

	wl_client_get_credentials((struct wl_client *)client, &pid, NULL, NULL);
	snprintf(path, sizeof(path), "/proc/%d/exe", (int)pid);
	n = readlink("/proc/self/exe", own, sizeof(own) - 1);
	m = readlink(path, its, sizeof(its) - 1);
	if (pid <= 0 || n <= 0 || m <= 0)
		return false;
	own[n] = its[m] = 0;
	if (!(name = strrchr(own, '/')) || strncmp(own, its, (size_t)(name + 1 - own)) != 0)
		return false;
	return strcmp(its + (name + 1 - own), "argonix-tablet") == 0;
}

static void
key(struct wl_client *client, struct wl_resource *resource, uint32_t code, uint32_t pressed)
{
	(void)client;
	if (resource != tablet.helper || (pressed && !keyboard_wanted()) || code == 0 || code >= KEY_COUNT || tablet.down[code] == !!pressed)
		return;
	tablet.down[code] = !!pressed;
	keyboard_handle_key(swc.seat->keyboard, get_time(), code,
	                    pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
}

static void
handle_turn(struct wl_client *client, struct wl_resource *resource, uint32_t quarters)
{
	(void)client;
	if (resource == tablet.helper && tablet.on && quarters < 4)
		turn((int)quarters);
}

static const struct pd_tablet_v1_interface tablet_impl = {
	.destroy = destroy_resource,
	.key = key,
	.turn = handle_turn,
};

static void
helper_gone(struct wl_resource *resource)
{
	if (resource != tablet.helper)
		return;
	for (uint32_t code = 0; code < KEY_COUNT; code++)
		if (tablet.down[code])
			keyboard_handle_key(swc.seat->keyboard, get_time(), code, WL_KEYBOARD_KEY_STATE_RELEASED);
	memset(tablet.down, 0, sizeof(tablet.down));
	tablet.helper = NULL;
	if (swc.active)
		turn(0);
}

static void
bind(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &pd_tablet_v1_interface, (int)version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	if (tablet.helper)
		helper_gone(tablet.helper);
	wl_resource_set_implementation(resource, &tablet_impl, NULL, &helper_gone);
	tablet.helper = resource;
	send_state();
}

bool
tablet_create(struct wl_display *display)
{
	FILE *file = fopen("/sys/class/dmi/id/chassis_type", "re");
	// for tests
	const char *said = getenv("ARGONIX_CHASSIS");
	int type = said ? atoi(said) : 0;

	if (file && !said && fscanf(file, "%d", &type) != 1)
		type = 0;
	if (file)
		fclose(file);
	// a tablet and one whose keyboard comes off. Those that only fold have a switch
	tablet.detachable = type == 30 || type == 32;
	tablet.capable = tablet.detachable || type == 31;
	tablet.room.focus.notify = &focus_changed;
	wl_signal_add(&swc.seat->keyboard->focus.event_signal, &tablet.room.focus);
	if (tablet.capable)
		tablet.settle = wl_event_loop_add_timer(swc.event_loop, &settled, NULL);
	update_soon();
	return wl_global_create(display, &pd_tablet_v1_interface, 1, NULL, &bind) != NULL;
}
