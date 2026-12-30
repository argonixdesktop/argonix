// idle.c - tells programs when nobody has used the computer for a while
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// ext-idle-notify for screen lockers and dimming, and idle-inhibit for the video players that hold them off.

#include <stdlib.h>
#include <wayland-server.h>

#include "idle.h"
#include "session_lock.h"
#include "compositor.h"
#include "internal.h"
#include "surface.h"
#include "util.h"
#include "view.h"

#include "ext-idle-notify-v1-server-protocol.h"
#include "idle-inhibit-unstable-v1-server-protocol.h"

struct notification {
	struct wl_resource *resource;
	struct wl_event_source *timer;
	int timeout;
	bool idle, ignores_inhibitors;
	struct wl_list link;
};

struct inhibitor {
	struct wl_resource *surface;
	struct wl_listener surface_destroy;
	struct wl_list link;
};

static struct wl_list notifications = { &notifications, &notifications };
static struct wl_list inhibitors = { &inhibitors, &inhibitors };

// a window that cannot be seen holds nothing off
static bool
inhibited(void)
{
	struct inhibitor *inhibitor;

	wl_list_for_each(inhibitor, &inhibitors, link) {
		struct surface *surface = inhibitor->surface ? wl_resource_get_user_data(inhibitor->surface) : NULL;
		struct compositor_view *view = surface && surface->view ? compositor_view(surface->view) : NULL;

		if (view && view->visible && session_lock_allows(view))
			return true;
	}
	return false;
}

static int
handle_timer(void *data)
{
	struct notification *notification = data;

	if (!notification->ignores_inhibitors && inhibited()) {
		wl_event_source_timer_update(notification->timer, notification->timeout);
		return 0;
	}
	notification->idle = true;
	ext_idle_notification_v1_send_idled(notification->resource);
	return 0;
}

static void
restart(struct notification *notification)
{
	if (notification->idle) {
		notification->idle = false;
		ext_idle_notification_v1_send_resumed(notification->resource);
	}
	wl_event_source_timer_update(notification->timer, notification->timeout);
}

void
idle_activity(void)
{
	struct notification *notification;

	wl_list_for_each(notification, &notifications, link)
		restart(notification);
}

static const struct ext_idle_notification_v1_interface notification_impl = {
	.destroy = destroy_resource,
};

static void
notification_destroy(struct wl_resource *resource)
{
	struct notification *notification = wl_resource_get_user_data(resource);

	wl_event_source_remove(notification->timer);
	wl_list_remove(&notification->link);
	free(notification);
}

static void
new_notification(struct wl_client *client, struct wl_resource *resource, uint32_t id, uint32_t timeout, bool ignores_inhibitors)
{
	struct notification *notification = calloc(1, sizeof(*notification));

	if (!notification)
		goto error0;
	// 0 would switch the timer off
	notification->timeout = timeout < 1 ? 1 : timeout > INT32_MAX ? INT32_MAX : (int)timeout;
	notification->ignores_inhibitors = ignores_inhibitors;
	if (!(notification->timer = wl_event_loop_add_timer(swc.event_loop, handle_timer, notification)))
		goto error1;
	notification->resource = wl_resource_create(client, &ext_idle_notification_v1_interface, wl_resource_get_version(resource), id);
	if (!notification->resource)
		goto error2;
	wl_resource_set_implementation(notification->resource, &notification_impl, notification, &notification_destroy);
	wl_list_insert(&notifications, &notification->link);
	restart(notification);
	return;

error2:
	wl_event_source_remove(notification->timer);
error1:
	free(notification);
error0:
	wl_resource_post_no_memory(resource);
}

static void
get_idle_notification(struct wl_client *client, struct wl_resource *resource, uint32_t id, uint32_t timeout, struct wl_resource *seat)
{
	(void)seat;
	new_notification(client, resource, id, timeout, false);
}

static void
get_input_idle_notification(struct wl_client *client, struct wl_resource *resource, uint32_t id, uint32_t timeout,
                            struct wl_resource *seat)
{
	(void)seat;
	new_notification(client, resource, id, timeout, true);
}

static const struct ext_idle_notifier_v1_interface notifier_impl = {
	.destroy = destroy_resource,
	.get_idle_notification = get_idle_notification,
	.get_input_idle_notification = get_input_idle_notification,
};

static void
bind_notifier(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &ext_idle_notifier_v1_interface, version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &notifier_impl, NULL, NULL);
}

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct inhibitor *inhibitor = wl_container_of(listener, inhibitor, surface_destroy);

	(void)data;
	wl_list_remove(&inhibitor->surface_destroy.link);
	inhibitor->surface = NULL;
}

static const struct zwp_idle_inhibitor_v1_interface inhibitor_impl = {
	.destroy = destroy_resource,
};

static void
inhibitor_destroy(struct wl_resource *resource)
{
	struct inhibitor *inhibitor = wl_resource_get_user_data(resource);

	if (inhibitor->surface)
		wl_list_remove(&inhibitor->surface_destroy.link);
	wl_list_remove(&inhibitor->link);
	free(inhibitor);
}

static void
create_inhibitor(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface)
{
	struct inhibitor *inhibitor = calloc(1, sizeof(*inhibitor));
	struct wl_resource *object = inhibitor ? wl_resource_create(client, &zwp_idle_inhibitor_v1_interface,
	                                                            wl_resource_get_version(resource), id) : NULL;

	if (!object) {
		free(inhibitor);
		wl_resource_post_no_memory(resource);
		return;
	}
	inhibitor->surface = surface;
	inhibitor->surface_destroy.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface, &inhibitor->surface_destroy);
	wl_list_insert(&inhibitors, &inhibitor->link);
	wl_resource_set_implementation(object, &inhibitor_impl, inhibitor, &inhibitor_destroy);
}

static const struct zwp_idle_inhibit_manager_v1_interface inhibit_manager_impl = {
	.destroy = destroy_resource,
	.create_inhibitor = create_inhibitor,
};

static void
bind_inhibit_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &zwp_idle_inhibit_manager_v1_interface, version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &inhibit_manager_impl, NULL, NULL);
}

bool
idle_create(struct wl_display *display)
{
	return wl_global_create(display, &ext_idle_notifier_v1_interface, 2, NULL, &bind_notifier) &&
	       wl_global_create(display, &zwp_idle_inhibit_manager_v1_interface, 1, NULL, &bind_inhibit_manager);
}
