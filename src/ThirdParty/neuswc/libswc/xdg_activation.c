// xdg_activation.c - programs bring a window to the front when the user asked for it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// The program the user works in asks for a token and hands it to another, which shows it to come to the front. A token
// asked for by any other program is worth nothing, so nobody takes the keyboard on their own.

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <wayland-server.h>

#include "xdg_activation.h"
#include "compositor.h"
#include "internal.h"
#include "keyboard.h"
#include "pointer.h"
#include "seat.h"
#include "surface.h"
#include "util.h"
#include "view.h"
#include "window.h"

#include "xdg-activation-v1-server-protocol.h"

#define TOKENS 32
#define TOKEN_MS 60000

// the newest tokens, the oldest is overwritten
static struct {
	char text[33];
	uint32_t time;
} tokens[TOKENS];
static unsigned next_token;

static void
set_serial(struct wl_client *client, struct wl_resource *resource, uint32_t serial, struct wl_resource *seat)
{
	(void)client, (void)resource, (void)serial, (void)seat;
}

static void
set_app_id(struct wl_client *client, struct wl_resource *resource, const char *app_id)
{
	(void)client, (void)resource, (void)app_id;
}

static void
set_surface(struct wl_client *client, struct wl_resource *resource, struct wl_resource *surface)
{
	(void)client, (void)resource, (void)surface;
}

static void
commit(struct wl_client *client, struct wl_resource *resource)
{
	uint64_t random[2];
	char text[33];

	if (wl_resource_get_user_data(resource)) {
		wl_resource_post_error(resource, XDG_ACTIVATION_TOKEN_V1_ERROR_ALREADY_USED, "this token was committed already");
		return;
	}
	wl_resource_set_user_data(resource, resource);
	if (getrandom(random, sizeof(random), 0) != sizeof(random)) {
		wl_resource_post_no_memory(resource);
		return;
	}
	snprintf(text, sizeof(text), "%016" PRIx64 "%016" PRIx64, random[0], random[1]);
	if (client == swc.seat->keyboard->focus.client || client == swc.seat->pointer->focus.client) {
		memcpy(tokens[next_token].text, text, sizeof(text));
		tokens[next_token].time = get_time();
		next_token = (next_token + 1) % TOKENS;
	}
	xdg_activation_token_v1_send_done(resource, text);
}

static const struct xdg_activation_token_v1_interface token_impl = {
	.set_serial = set_serial,
	.set_app_id = set_app_id,
	.set_surface = set_surface,
	.commit = commit,
	.destroy = destroy_resource,
};

static void
get_activation_token(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct wl_resource *token = wl_resource_create(client, &xdg_activation_token_v1_interface, wl_resource_get_version(resource), id);

	if (!token) {
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(token, &token_impl, NULL, NULL);
}

static void
activate(struct wl_client *client, struct wl_resource *resource, const char *text, struct wl_resource *surface_resource)
{
	struct surface *surface = wl_resource_get_user_data(surface_resource);
	struct compositor_view *view = surface->view ? compositor_view(surface->view) : NULL;

	(void)client, (void)resource;
	for (unsigned i = 0; i < TOKENS; i++) {
		if (!tokens[i].text[0] || strcmp(tokens[i].text, text) != 0)
			continue;
		// good once
		tokens[i].text[0] = '\0';
		if (get_time() - tokens[i].time < TOKEN_MS && view && view->window && view->window->managed)
			window_activate(view->window);
		return;
	}
}

static const struct xdg_activation_v1_interface activation_impl = {
	.destroy = destroy_resource,
	.get_activation_token = get_activation_token,
	.activate = activate,
};

static void
bind_activation(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &xdg_activation_v1_interface, version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &activation_impl, NULL, NULL);
}

struct wl_global *
xdg_activation_create(struct wl_display *display)
{
	return wl_global_create(display, &xdg_activation_v1_interface, 1, NULL, &bind_activation);
}
