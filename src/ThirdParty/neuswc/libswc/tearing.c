// tearing.c - wp-tearing-control-v1: a game asks for its frames at once, not at the display's next refresh
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// The wish is kept with the surface. compositor.c follows it for a window that covers its whole screen, unless Settings says no.

#include "tearing.h"
#include "surface.h"
#include "util.h"

#include "tearing-control-v1-server-protocol.h"
#include <stdlib.h>
#include <wayland-server.h>

struct tearing {
	struct surface *surface;
	struct wl_listener surface_destroy;
};

static void
wish(struct surface *surface, bool tearing)
{
	surface->pending.state.tearing = tearing;
	surface->pending.commit |= SURFACE_COMMIT_TEARING;
}

static void
set_presentation_hint(struct wl_client *client, struct wl_resource *resource, uint32_t hint)
{
	struct tearing *tearing = wl_resource_get_user_data(resource);

	if (tearing->surface)
		wish(tearing->surface, hint == WP_TEARING_CONTROL_V1_PRESENTATION_HINT_ASYNC);
}

static const struct wp_tearing_control_v1_interface tearing_impl = {
	.set_presentation_hint = set_presentation_hint,
	.destroy = destroy_resource,
};

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct tearing *tearing = wl_container_of(listener, tearing, surface_destroy);

	tearing->surface = NULL;
}

static void
tearing_destroyed(struct wl_resource *resource)
{
	struct tearing *tearing = wl_resource_get_user_data(resource);

	if (tearing->surface) {
		wish(tearing->surface, false);
		wl_list_remove(&tearing->surface_destroy.link);
	}
	free(tearing);
}

static void
get_tearing_control(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface_resource)
{
	struct tearing *tearing;
	struct wl_resource *made;

	if (wl_resource_get_destroy_listener(surface_resource, handle_surface_destroy)) {
		wl_resource_post_error(resource, WP_TEARING_CONTROL_MANAGER_V1_ERROR_TEARING_CONTROL_EXISTS, "the surface has one already");
		return;
	}
	tearing = calloc(1, sizeof(*tearing));
	made = tearing ? wl_resource_create(client, &wp_tearing_control_v1_interface, wl_resource_get_version(resource), id) : NULL;
	if (!made) {
		free(tearing);
		wl_resource_post_no_memory(resource);
		return;
	}
	tearing->surface = wl_resource_get_user_data(surface_resource);
	tearing->surface_destroy.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface_resource, &tearing->surface_destroy);
	wl_resource_set_implementation(made, &tearing_impl, tearing, tearing_destroyed);
}

static const struct wp_tearing_control_manager_v1_interface manager_impl = {
	.destroy = destroy_resource,
	.get_tearing_control = get_tearing_control,
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &wp_tearing_control_manager_v1_interface, version, id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

bool
tearing_control_create(struct wl_display *display)
{
	return wl_global_create(display, &wp_tearing_control_manager_v1_interface, 1, NULL, bind_manager) != NULL;
}
