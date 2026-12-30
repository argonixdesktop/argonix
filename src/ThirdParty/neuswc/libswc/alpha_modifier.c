// alpha_modifier.c - wp-alpha-modifier-v1: a program fades a window without drawing it again
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// The factor is kept with the surface as how much it is faded, so a surface nobody asked anything for is whole. compositor.c draws it.

#include "alpha_modifier.h"
#include "surface.h"
#include "util.h"

#include "alpha-modifier-v1-server-protocol.h"
#include <stdlib.h>
#include <wayland-server.h>

struct modifier {
	struct surface *surface;
	struct wl_listener surface_destroy;
};

static void
wish(struct surface *surface, uint32_t faded)
{
	surface->pending.state.faded = faded;
	surface->pending.commit |= SURFACE_COMMIT_ALPHA;
}

static void
set_multiplier(struct wl_client *client, struct wl_resource *resource, uint32_t factor)
{
	struct modifier *modifier = wl_resource_get_user_data(resource);

	if (!modifier->surface) {
		wl_resource_post_error(resource, WP_ALPHA_MODIFIER_SURFACE_V1_ERROR_NO_SURFACE, "the surface is gone");
		return;
	}
	wish(modifier->surface, UINT32_MAX - factor);
}

static const struct wp_alpha_modifier_surface_v1_interface modifier_impl = {
	.set_multiplier = set_multiplier,
	.destroy = destroy_resource,
};

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct modifier *modifier = wl_container_of(listener, modifier, surface_destroy);

	modifier->surface = NULL;
}

static void
modifier_destroyed(struct wl_resource *resource)
{
	struct modifier *modifier = wl_resource_get_user_data(resource);

	if (modifier->surface) {
		wish(modifier->surface, 0);
		wl_list_remove(&modifier->surface_destroy.link);
	}
	free(modifier);
}

static void
get_surface(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface_resource)
{
	struct modifier *modifier;
	struct wl_resource *made;

	if (wl_resource_get_destroy_listener(surface_resource, handle_surface_destroy)) {
		wl_resource_post_error(resource, WP_ALPHA_MODIFIER_V1_ERROR_ALREADY_CONSTRUCTED, "the surface has one already");
		return;
	}
	modifier = calloc(1, sizeof(*modifier));
	made = modifier ? wl_resource_create(client, &wp_alpha_modifier_surface_v1_interface, wl_resource_get_version(resource), id) : NULL;
	if (!made) {
		free(modifier);
		wl_resource_post_no_memory(resource);
		return;
	}
	modifier->surface = wl_resource_get_user_data(surface_resource);
	modifier->surface_destroy.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface_resource, &modifier->surface_destroy);
	wl_resource_set_implementation(made, &modifier_impl, modifier, modifier_destroyed);
}

static const struct wp_alpha_modifier_v1_interface manager_impl = {
	.destroy = destroy_resource,
	.get_surface = get_surface,
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &wp_alpha_modifier_v1_interface, version, id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

bool
alpha_modifier_create(struct wl_display *display)
{
	return wl_global_create(display, &wp_alpha_modifier_v1_interface, 1, NULL, bind_manager) != NULL;
}
