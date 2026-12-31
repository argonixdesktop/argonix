// session_lock.c - ext-session-lock-v1: while locked only the lock program's surfaces are drawn and get input
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#include "session_lock.h"
#include "tablet.h"
#include "compositor.h"
#include "internal.h"
#include "keyboard.h"
#include "output.h"
#include "pointer.h"
#include "screen.h"
#include "seat.h"
#include "surface.h"
#include "util.h"
#include "view.h"
#ifdef __linux__
#include "touch.h"
#endif

#include "ext-session-lock-v1-server-protocol.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

struct lock_surface {
	struct wl_resource *resource;
	struct compositor_view *view;
	struct view_handler view_handler;
	struct wl_resource *lock;
	struct screen *screen;
	struct wl_listener surface_destroy, surface_commit, screen_destroy;
	uint32_t serial;
	bool acked;
	struct wl_list link;
};

static struct {
	bool locked;
	// the program that locked. NULL while locked after it died: the next one that asks takes over
	struct wl_resource *owner;
	bool told;
	// the displays that may still show the desktop
	uint32_t waiting;
	struct wl_list surfaces;
	struct compositor_view *keyboard;
	struct wl_listener keyboard_destroy;
	// exists while locked, so a compositor started again after a crash starts locked
	const char *file;
	// input is locked already, the last picture stays until the lock program has drawn its first
	bool holding;
	uint32_t held_since;
} state = { .surfaces = { &state.surfaces, &state.surfaces } };

bool
session_locked(void)
{
	return state.locked;
}

bool
session_lock_allows(struct compositor_view *view)
{
	struct lock_surface *surface;

	if (!state.locked)
		return true;
	while (view && view->parent && view->parent != view)
		view = view->parent;
	if (view && view->on_screen_keyboard)
		return true;
	wl_list_for_each(surface, &state.surfaces, link)
		if (surface->view == view && surface->lock && surface->lock == state.owner)
			return true;
	return false;
}

static void
forget_keyboard(void)
{
	if (state.keyboard)
		wl_list_remove(&state.keyboard_destroy.link);
	state.keyboard = NULL;
}

static void
handle_keyboard_destroy(struct wl_listener *listener, void *data)
{
	(void)listener, (void)data;
	forget_keyboard();
}

void
session_lock_wants_keyboard(struct compositor_view *view)
{
	forget_keyboard();
	if (!view)
		return;
	state.keyboard = view;
	state.keyboard_destroy.notify = handle_keyboard_destroy;
	wl_signal_add(&view->destroy_signal, &state.keyboard_destroy);
}

static void
tell_locked(void)
{
	struct screen *screen;
	uint32_t present = 0;

	wl_list_for_each(screen, &swc.screens, link)
		present |= screen_mask(screen);
	state.waiting &= present;
	if (!state.owner || state.told || state.waiting)
		return;
	state.told = true;
	ext_session_lock_v1_send_locked(state.owner);
}

void
session_lock_presented(uint32_t screens)
{
	if (!state.locked)
		return;
	state.waiting &= ~screens;
	tell_locked();
}

// longer than a lock program needs, and what is on screen may stay no longer
#define HOLD_MS 400

static void
hold_ends(void)
{
	if (!state.holding)
		return;
	state.holding = false;
	compositor_damage_all();
}

bool
session_lock_holds_picture(void)
{
	struct lock_surface *surface;
	struct screen *screen;

	if (!state.holding)
		return false;
	wl_list_for_each(screen, &swc.screens, link) {
		bool drawn = false;

		wl_list_for_each(surface, &state.surfaces, link)
			if (surface->screen == screen && surface->lock == state.owner && surface->view->visible)
				drawn = true;
		if (!drawn && get_time() - state.held_since < HOLD_MS)
			return true;
	}
	hold_ends();
	return false;
}

static void
lock_now(void)
{
	struct compositor_view *had = swc.seat->keyboard->focus.view;

	state.locked = true;
	state.waiting = ~0u;
	if (state.file) {
		int fd = open(state.file, O_CREAT | O_WRONLY | O_CLOEXEC, 0600);

		if (fd < 0)
			WARNING("Could not write %s, a crash would unlock the session\n", state.file);
		else
			close(fd);
	}
#ifdef __linux__
	touch_handle_cancel();
#endif
	keyboard_set_focus(swc.seat->keyboard, NULL);
	session_lock_wants_keyboard(had);
	pointer_set_focus(swc.seat->pointer, NULL);
	compositor_damage_all();
	tablet_lock_changed();
}

// what is under the pointer changed without it moving
static void
find_pointer(void)
{
	struct pointer *pointer = swc.seat->pointer;

	pointer_set_focus(pointer, NULL);
	pointer_handle_absolute_motion(pointer, get_time(), pointer->x, pointer->y);
	pointer_handle_frame(pointer);
}

static void
unlock_now(void)
{
	struct compositor_view *view = state.keyboard;

	state.locked = false;
	hold_ends();
	if (state.file)
		unlink(state.file);
	forget_keyboard();
	keyboard_set_focus(swc.seat->keyboard, view && view->visible ? view : NULL);
	find_pointer();
	compositor_damage_all();
	tablet_lock_changed();
}

static void
set_position(struct lock_surface *surface)
{
	// the password is at the bottom, it slides up for the on-screen keyboard
	if (surface->screen)
		view_move(&surface->view->base, surface->screen->base.geometry.x,
		          surface->screen->base.geometry.y - tablet_keyboard_height(surface->screen));
}

void
session_lock_make_room(void)
{
	struct lock_surface *surface;

	wl_list_for_each(surface, &state.surfaces, link)
		if (surface->view->visible)
			set_position(surface);
}

static void
configure(struct lock_surface *surface)
{
	surface->serial = wl_display_next_serial(swc.display);
	ext_session_lock_surface_v1_send_configure(surface->resource, surface->serial, surface->screen->base.geometry.width,
	                                           surface->screen->base.geometry.height);
}

void
session_lock_screen_resized(struct screen *screen)
{
	struct lock_surface *surface;

	// the saved places of the displays are set before anything else exists
	wl_list_for_each(surface, &state.surfaces, link)
		if (surface->screen == screen) {
			set_position(surface);
			configure(surface);
		}
}

static void
handle_attach(struct view_handler *handler)
{
	struct lock_surface *surface = wl_container_of(handler, surface, view_handler);
	struct keyboard *keyboard = swc.seat->keyboard;

	if (!surface->view->base.buffer) {
		wl_resource_post_error(surface->resource, EXT_SESSION_LOCK_SURFACE_V1_ERROR_NULL_BUFFER, "a lock surface always has a buffer");
		return;
	}
	set_position(surface);
	if (!surface->view->visible) {
		compositor_view_show(surface->view);
		if (state.locked)
			find_pointer();
	}
	// the first one has the keyboard until another is clicked
	if (state.locked && surface->lock == state.owner && !keyboard->focus.view)
		keyboard_set_focus(keyboard, surface->view);
}

static const struct view_handler_impl view_handler_impl = {
	.attach = handle_attach,
};

static void
handle_surface_commit(struct wl_listener *listener, void *data)
{
	struct lock_surface *surface = wl_container_of(listener, surface, surface_commit);

	(void)data;
	if (!surface->acked)
		wl_resource_post_error(surface->resource, EXT_SESSION_LOCK_SURFACE_V1_ERROR_COMMIT_BEFORE_FIRST_ACK,
		                       "commit before the first ack_configure");
}

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct lock_surface *surface = wl_container_of(listener, surface, surface_destroy);

	(void)data;
	wl_resource_destroy(surface->resource);
}

static void
handle_screen_destroy(struct wl_listener *listener, void *data)
{
	struct lock_surface *surface = wl_container_of(listener, surface, screen_destroy);

	(void)data;
	wl_list_remove(&surface->screen_destroy.link);
	wl_list_init(&surface->screen_destroy.link);
	surface->screen = NULL;
	compositor_view_hide(surface->view);
}

static void
destroy_lock_surface(struct wl_resource *resource)
{
	struct lock_surface *surface = wl_resource_get_user_data(resource);
	bool typed = swc.seat->keyboard->focus.view == surface->view;
	struct lock_surface *other;

	wl_list_remove(&surface->surface_destroy.link);
	wl_list_remove(&surface->surface_commit.link);
	wl_list_remove(&surface->screen_destroy.link);
	wl_list_remove(&surface->link);
	compositor_view_destroy(surface->view);
	free(surface);
	if (!typed || !state.locked)
		return;
	wl_list_for_each(other, &state.surfaces, link)
		if (other->lock == state.owner && other->view->visible) {
			keyboard_set_focus(swc.seat->keyboard, other->view);
			break;
		}
}

static void
ack_configure(struct wl_client *client, struct wl_resource *resource, uint32_t serial)
{
	struct lock_surface *surface = wl_resource_get_user_data(resource);

	(void)client;
	if ((int32_t)(surface->serial - serial) < 0) {
		wl_resource_post_error(resource, EXT_SESSION_LOCK_SURFACE_V1_ERROR_INVALID_SERIAL, "no configure has this serial");
		return;
	}
	surface->acked = true;
}

static const struct ext_session_lock_surface_v1_interface lock_surface_impl = {
	.destroy = destroy_resource,
	.ack_configure = ack_configure,
};

static void
get_lock_surface(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface_resource,
                 struct wl_resource *output_resource)
{
	struct surface *surface = wl_resource_get_user_data(surface_resource);
	struct output *output = wl_resource_get_user_data(output_resource);
	struct screen *screen = output ? output->screen : NULL;
	struct lock_surface *made, *other;

	if (surface->role) {
		wl_resource_post_error(resource, EXT_SESSION_LOCK_V1_ERROR_ROLE, "the surface has a role");
		return;
	}
	if (surface_has_buffer(surface)) {
		wl_resource_post_error(resource, EXT_SESSION_LOCK_V1_ERROR_ALREADY_CONSTRUCTED, "the surface has a buffer");
		return;
	}
	wl_list_for_each(other, &state.surfaces, link)
		if (screen && other->screen == screen && other->lock == resource) {
			wl_resource_post_error(resource, EXT_SESSION_LOCK_V1_ERROR_DUPLICATE_OUTPUT, "the output has a lock surface");
			return;
		}

	if (!(made = calloc(1, sizeof(*made))))
		goto error0;
	if (!(made->resource = wl_resource_create(client, &ext_session_lock_surface_v1_interface, wl_resource_get_version(resource), id)))
		goto error1;
	if (!(made->view = compositor_create_view(surface)))
		goto error2;
	surface_set_role(surface, made->resource);
	made->lock = resource;
	made->screen = screen;
	made->view_handler.impl = &view_handler_impl;
	made->surface_destroy.notify = handle_surface_destroy;
	made->surface_commit.notify = handle_surface_commit;
	made->screen_destroy.notify = handle_screen_destroy;
	wl_resource_set_implementation(made->resource, &lock_surface_impl, made, destroy_lock_surface);
	wl_resource_add_destroy_listener(surface->resource, &made->surface_destroy);
	wl_signal_add(&surface->signal.commit, &made->surface_commit);
	wl_list_insert(&made->view->base.handlers, &made->view_handler.link);
	wl_list_insert(state.surfaces.prev, &made->link);
	made->view->focus_on_click = true;
	compositor_view_set_stack_layer(made->view, STACK_LAYER_OVERLAY, true);
	// an output that is gone gets no picture, the surface stays unconfigured
	wl_list_init(&made->screen_destroy.link);
	if (screen) {
		wl_signal_add(&screen->destroy_signal, &made->screen_destroy);
		configure(made);
	}
	return;

error2:
	wl_resource_destroy(made->resource);
error1:
	free(made);
error0:
	wl_client_post_no_memory(client);
}

static void
unlock_and_destroy(struct wl_client *client, struct wl_resource *resource)
{
	(void)client;
	if (resource != state.owner || !state.told) {
		wl_resource_post_error(resource, EXT_SESSION_LOCK_V1_ERROR_INVALID_UNLOCK, "the session was not locked by this object");
		return;
	}
	state.owner = NULL;
	unlock_now();
	wl_resource_destroy(resource);
}

static void
destroy_lock(struct wl_client *client, struct wl_resource *resource)
{
	(void)client;
	if (resource == state.owner && state.told) {
		wl_resource_post_error(resource, EXT_SESSION_LOCK_V1_ERROR_INVALID_DESTROY, "the session is locked");
		return;
	}
	// given up before it was locked: the desktop comes back
	if (resource == state.owner) {
		state.owner = NULL;
		unlock_now();
	}
	wl_resource_destroy(resource);
}

static const struct ext_session_lock_v1_interface lock_impl = {
	.destroy = destroy_lock,
	.get_lock_surface = get_lock_surface,
	.unlock_and_destroy = unlock_and_destroy,
};

// also when its program died: the session stays locked, on plain screens
static void
handle_lock_destroy(struct wl_resource *resource)
{
	struct lock_surface *surface;

	wl_list_for_each(surface, &state.surfaces, link)
		if (surface->lock == resource)
			surface->lock = NULL;
	if (resource != state.owner)
		return;
	state.owner = NULL;
	hold_ends();
	keyboard_set_focus(swc.seat->keyboard, NULL);
	pointer_set_focus(swc.seat->pointer, NULL);
	compositor_damage_all();
}

static void
lock(struct wl_client *client, struct wl_resource *manager, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &ext_session_lock_v1_interface, wl_resource_get_version(manager), id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &lock_impl, NULL, handle_lock_destroy);
	if (state.owner) {
		ext_session_lock_v1_send_finished(resource);
		return;
	}
	state.owner = resource;
	state.told = false;
	if (!state.locked) {
		state.holding = true;
		state.held_since = get_time();
		lock_now();
	}
	tell_locked();
}

static const struct ext_session_lock_manager_v1_interface manager_impl = {
	.destroy = destroy_resource,
	.lock = lock,
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &ext_session_lock_manager_v1_interface, version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

bool
session_lock_create(struct wl_display *display)
{
	state.file = getenv("ARGON_LOCK_FILE");
	if (state.file && access(state.file, F_OK) == 0) {
		state.locked = true;
		state.waiting = ~0u;
	}
	return wl_global_create(display, &ext_session_lock_manager_v1_interface, 1, NULL, bind_manager) != NULL;
}
