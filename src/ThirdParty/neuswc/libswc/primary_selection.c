// primary_selection.c - the text selected last, pasted with the middle button
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-server.h>

#include "primary_selection.h"
#include "internal.h"
#include "keyboard.h"
#include "seat.h"
#include "util.h"

#include "primary-selection-unstable-v1-server-protocol.h"

struct source {
	struct wl_resource *resource;
	struct wl_array types;
	struct wl_list offers;
};

static struct source *selection;
static struct wl_list devices = { &devices, &devices };

static void
receive(struct wl_client *client, struct wl_resource *resource, const char *mime_type, int fd)
{
	struct source *source = wl_resource_get_user_data(resource);

	(void)client;
	// NULL once the source is gone
	if (source)
		zwp_primary_selection_source_v1_send_send(source->resource, mime_type, fd);
	close(fd);
}

static const struct zwp_primary_selection_offer_v1_interface offer_impl = {
	.receive = receive,
	.destroy = destroy_resource,
};

static void
offer_to_device(struct wl_resource *device)
{
	struct wl_resource *offer = NULL;
	char **type;

	if (selection) {
		offer = wl_resource_create(wl_resource_get_client(device), &zwp_primary_selection_offer_v1_interface,
		                           wl_resource_get_version(device), 0);
		if (!offer) {
			wl_resource_post_no_memory(device);
			return;
		}
		wl_resource_set_implementation(offer, &offer_impl, selection, &remove_resource);
		wl_list_insert(&selection->offers, wl_resource_get_link(offer));
		zwp_primary_selection_device_v1_send_data_offer(device, offer);
		wl_array_for_each(type, &selection->types)
			zwp_primary_selection_offer_v1_send_offer(offer, *type);
	}
	zwp_primary_selection_device_v1_send_selection(device, offer);
}

void
primary_selection_offer(struct wl_client *client)
{
	struct wl_resource *device;

	wl_resource_for_each(device, &devices)
		if (wl_resource_get_client(device) == client)
			offer_to_device(device);
}

static void
select_source(struct source *source)
{
	struct source *old = selection;

	if (source == old)
		return;
	selection = source;
	if (old)
		zwp_primary_selection_source_v1_send_cancelled(old->resource);
	if (swc.seat->keyboard->focus.client)
		primary_selection_offer(swc.seat->keyboard->focus.client);
}

static void
set_selection(struct wl_client *client, struct wl_resource *resource, struct wl_resource *source, uint32_t serial)
{
	(void)resource;
	(void)serial;
	// only the program being worked in, others would replace what the user selected
	if (client != swc.seat->keyboard->focus.client) {
		if (source)
			zwp_primary_selection_source_v1_send_cancelled(source);
		return;
	}
	select_source(source ? wl_resource_get_user_data(source) : NULL);
}

static const struct zwp_primary_selection_device_v1_interface device_impl = {
	.set_selection = set_selection,
	.destroy = destroy_resource,
};

static void
source_offer(struct wl_client *client, struct wl_resource *resource, const char *mime_type)
{
	struct source *source = wl_resource_get_user_data(resource);
	char *copy = strdup(mime_type), **slot = copy ? wl_array_add(&source->types, sizeof(*slot)) : NULL;

	(void)client;
	if (!slot) {
		free(copy);
		wl_resource_post_no_memory(resource);
		return;
	}
	*slot = copy;
}

static const struct zwp_primary_selection_source_v1_interface source_impl = {
	.offer = source_offer,
	.destroy = destroy_resource,
};

static void
source_destroy(struct wl_resource *resource)
{
	struct source *source = wl_resource_get_user_data(resource);
	struct wl_resource *offer, *next;
	char **type;

	wl_resource_for_each_safe(offer, next, &source->offers) {
		wl_list_remove(wl_resource_get_link(offer));
		wl_list_init(wl_resource_get_link(offer));
		wl_resource_set_user_data(offer, NULL);
	}
	if (selection == source) {
		selection = NULL;
		if (swc.seat && swc.seat->keyboard->focus.client)
			primary_selection_offer(swc.seat->keyboard->focus.client);
	}
	wl_array_for_each(type, &source->types)
		free(*type);
	wl_array_release(&source->types);
	free(source);
}

static void
create_source(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct source *source = calloc(1, sizeof(*source));

	if (!source || !(source->resource = wl_resource_create(client, &zwp_primary_selection_source_v1_interface,
	                                                       wl_resource_get_version(resource), id))) {
		free(source);
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_array_init(&source->types);
	wl_list_init(&source->offers);
	wl_resource_set_implementation(source->resource, &source_impl, source, &source_destroy);
}

static void
get_device(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *seat)
{
	struct wl_resource *device = wl_resource_create(client, &zwp_primary_selection_device_v1_interface,
	                                                wl_resource_get_version(resource), id);

	(void)seat;
	if (!device) {
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(device, &device_impl, NULL, &remove_resource);
	wl_list_insert(&devices, wl_resource_get_link(device));
	if (client == swc.seat->keyboard->focus.client)
		offer_to_device(device);
}

static const struct zwp_primary_selection_device_manager_v1_interface manager_impl = {
	.create_source = create_source,
	.get_device = get_device,
	.destroy = destroy_resource,
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &zwp_primary_selection_device_manager_v1_interface, version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

struct wl_global *
primary_selection_create(struct wl_display *display)
{
	return wl_global_create(display, &zwp_primary_selection_device_manager_v1_interface, 1, NULL, &bind_manager);
}
