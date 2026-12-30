// wlr-output-management-unstable-v1 for neuswc: each screen's output is a head with the modes its framebuffer
// offers, and a configuration that picks one of them switches the display mode

#include "output_management.h"
#include "internal.h"
#include "mode.h"
#include "output.h"
#include "screen.h"
#include "util.h"
#ifdef ENABLE_DRM
#include "displays.h"
#include "drm.h"
#endif
#include "window_position.h"

#include "wlr-output-management-unstable-v1-server-protocol.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server.h>

struct om_client {
	struct wl_resource *resource;
	struct wl_list heads;
	struct wl_list link;
};

struct om_head {
	struct wl_resource *resource;
	struct output *output;
	struct wl_array modes; // wl_resource *, one per output mode in order
	struct om_client *client;
	struct wl_list link;
};

struct om_config_head {
	struct wl_resource *resource;
	struct output *output;
	struct mode *mode;
	uint32_t custom_width, custom_height;
	bool off, placed, turned;
	int32_t x, y, transform;
	// 0 when it was not asked for
	float scale;
	struct wl_list link;
};

struct om_config {
	struct wl_resource *resource;
	uint32_t serial;
	bool used;
	bool failed;
	struct wl_list heads;
};

static struct {
	struct wl_global *global;
	struct wl_list clients;
	uint32_t serial;
} om;

static struct output *
screen_output(struct screen *screen)
{
	return wl_list_empty(&screen->outputs) ? NULL : wl_container_of(screen->outputs.next, (struct output *)NULL, link);
}

static void
resource_destroy(struct wl_client *client, struct wl_resource *resource)
{
	(void)client;
	wl_resource_destroy(resource);
}

static const struct zwlr_output_mode_v1_interface mode_impl = {
    .release = resource_destroy,
};

static void
head_free(struct om_head *head)
{
	struct wl_resource **mode;

	wl_array_for_each(mode, &head->modes)
	{
		if (*mode)
			wl_resource_set_user_data(*mode, NULL);
	}
	wl_array_release(&head->modes);
	wl_list_remove(&head->link);
	free(head);
}

static void
head_destroyed(struct wl_resource *resource)
{
	struct om_head *head = wl_resource_get_user_data(resource);

	if (head)
		head_free(head);
}

static const struct zwlr_output_head_v1_interface head_impl = {
    .release = resource_destroy,
};

// the mode resource a client holds for one of the output's modes
static struct wl_resource *
head_mode_resource(struct om_head *head, const struct mode *wanted)
{
	struct wl_resource **resource = head->modes.data;
	struct mode *mode;
	size_t i = 0;

	wl_array_for_each(mode, &head->output->modes)
	{
		if (mode_equal(mode, wanted))
			return resource[i];
		i++;
	}
	return NULL;
}

static void
send_head_state(struct om_head *head)
{
	struct screen *screen = head->output->screen;
	struct wl_resource *current;

	if (!screen) {
		zwlr_output_head_v1_send_enabled(head->resource, 0);
		return;
	}
	current = head_mode_resource(head, &screen->planes.primary.mode);

	zwlr_output_head_v1_send_enabled(head->resource, 1);
	if (current)
		zwlr_output_head_v1_send_current_mode(head->resource, current);
	zwlr_output_head_v1_send_position(head->resource, screen->base.geometry.x, screen->base.geometry.y);
	zwlr_output_head_v1_send_transform(head->resource, screen->transform);
	zwlr_output_head_v1_send_scale(head->resource, wl_fixed_from_double(screen->scale));
}

static void
send_head(struct om_client *client, struct output *output)
{
	struct wl_client *wl = wl_resource_get_client(client->resource);
	uint32_t version = wl_resource_get_version(client->resource);
	struct om_head *head = calloc(1, sizeof(*head));
	struct mode *mode;

	if (!head)
		return;
	head->resource = wl_resource_create(wl, &zwlr_output_head_v1_interface, version, 0);
	if (!head->resource) {
		free(head);
		return;
	}
	head->output = output;
	head->client = client;
	wl_array_init(&head->modes);
	wl_list_insert(&client->heads, &head->link);
	wl_resource_set_implementation(head->resource, &head_impl, head, &head_destroyed);
	zwlr_output_manager_v1_send_head(client->resource, head->resource);
	zwlr_output_head_v1_send_name(head->resource, output->name);
	zwlr_output_head_v1_send_description(head->resource, output->model[0] ? output->model : output->name);
	if (output->physical_width && output->physical_height)
		zwlr_output_head_v1_send_physical_size(head->resource, output->physical_width, output->physical_height);
	wl_array_for_each(mode, &output->modes)
	{
		struct wl_resource **slot = wl_array_add(&head->modes, sizeof(*slot));
		struct wl_resource *resource = wl_resource_create(wl, &zwlr_output_mode_v1_interface, version < 3 ? version : 3, 0);

		if (!slot)
			break;
		*slot = resource;
		if (!resource)
			continue;
		wl_resource_set_implementation(resource, &mode_impl, mode, NULL);
		zwlr_output_head_v1_send_mode(head->resource, resource);
		zwlr_output_mode_v1_send_size(resource, mode->width, mode->height);
		zwlr_output_mode_v1_send_refresh(resource, mode->refresh);
		if (mode->preferred)
			zwlr_output_mode_v1_send_preferred(resource);
	}
	if (version >= 2) {
		char make[4] = "";

		snprintf(make, sizeof(make), "%s", output->identity);
		zwlr_output_head_v1_send_make(head->resource, make[0] ? make : "Unknown");
		zwlr_output_head_v1_send_model(head->resource, output->model[0] ? output->model : output->name);
		if (output->identity[0])
			zwlr_output_head_v1_send_serial_number(head->resource, output->identity);
	}
	send_head_state(head);
}

#pragma mark configurations

static void
config_head_destroyed(struct wl_resource *resource)
{
	struct om_config_head *head = wl_resource_get_user_data(resource);

	if (!head)
		return;
	wl_list_remove(&head->link);
	free(head);
}

static void
config_head_set_mode(struct wl_client *client, struct wl_resource *resource, struct wl_resource *mode)
{
	struct om_config_head *head = wl_resource_get_user_data(resource);

	(void)client;
	head->mode = mode ? wl_resource_get_user_data(mode) : NULL;
	head->custom_width = head->custom_height = 0;
}

static void
config_head_set_custom_mode(struct wl_client *client, struct wl_resource *resource, int32_t width,
                            int32_t height, int32_t refresh)
{
	struct om_config_head *head = wl_resource_get_user_data(resource);

	(void)client;
	(void)refresh;
	head->mode = NULL;
	head->custom_width = width > 0 ? (uint32_t)width : 0;
	head->custom_height = height > 0 ? (uint32_t)height : 0;
}

static void
config_head_set_position(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y)
{
	struct om_config_head *head = wl_resource_get_user_data(resource);

	(void)client;
	head->placed = true;
	head->x = x, head->y = y;
}

static void
config_head_set_transform(struct wl_client *client, struct wl_resource *resource, int32_t transform)
{
	struct om_config_head *head = wl_resource_get_user_data(resource);

	(void)client;
	if (transform < 0 || transform > WL_OUTPUT_TRANSFORM_FLIPPED_270) {
		wl_resource_post_error(resource, ZWLR_OUTPUT_CONFIGURATION_HEAD_V1_ERROR_INVALID_TRANSFORM, "no such transform");
		return;
	}
	head->turned = true;
	head->transform = transform;
}

static void
config_head_set_scale(struct wl_client *client, struct wl_resource *resource, wl_fixed_t scale)
{
	struct om_config_head *head = wl_resource_get_user_data(resource);

	(void)client;
	if (scale <= 0) {
		wl_resource_post_error(resource, ZWLR_OUTPUT_CONFIGURATION_HEAD_V1_ERROR_INVALID_SCALE, "a scale is more than 0");
		return;
	}
	// a hundredth is as fine as people set it, the protocol's 256ths would turn 1.35 into 1.3516
	head->scale = roundf((float)wl_fixed_to_double(scale) * 100) / 100;
}

static void
config_head_ignore_adaptive_sync(struct wl_client *client, struct wl_resource *resource, uint32_t state)
{
	(void)client;
	(void)resource;
	(void)state;
}

static const struct zwlr_output_configuration_head_v1_interface config_head_impl = {
    .set_mode = config_head_set_mode,
    .set_custom_mode = config_head_set_custom_mode,
    .set_position = config_head_set_position,
    .set_transform = config_head_set_transform,
    .set_scale = config_head_set_scale,
    .set_adaptive_sync = config_head_ignore_adaptive_sync,
};

static void
config_destroyed(struct wl_resource *resource)
{
	struct om_config *config = wl_resource_get_user_data(resource);
	struct om_config_head *head, *next;

	wl_list_for_each_safe(head, next, &config->heads, link)
	{
		if (head->resource)
			wl_resource_set_user_data(head->resource, NULL);
		wl_list_remove(&head->link);
		free(head);
	}
	free(config);
}

static void
config_enable_head(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *head_resource)
{
	struct om_config *config = wl_resource_get_user_data(resource);
	struct om_head *head = wl_resource_get_user_data(head_resource);
	struct om_config_head *config_head = calloc(1, sizeof(*config_head));

	if (!config_head) {
		wl_client_post_no_memory(client);
		return;
	}
	config_head->resource = wl_resource_create(client, &zwlr_output_configuration_head_v1_interface,
	                                           wl_resource_get_version(resource), id);
	if (!config_head->resource) {
		free(config_head);
		wl_client_post_no_memory(client);
		return;
	}
	config_head->output = head ? head->output : NULL;
	wl_list_insert(&config->heads, &config_head->link);
	wl_resource_set_implementation(config_head->resource, &config_head_impl, config_head, &config_head_destroyed);
	if (!head)
		config->failed = true;
}

static void
config_disable_head(struct wl_client *client, struct wl_resource *resource, struct wl_resource *head_resource)
{
	struct om_config *config = wl_resource_get_user_data(resource);
#ifdef ENABLE_DRM
	struct om_head *head = wl_resource_get_user_data(head_resource);
	struct om_config_head *config_head = calloc(1, sizeof(*config_head));

	if (!config_head) {
		wl_client_post_no_memory(client);
		return;
	}
	config_head->output = head ? head->output : NULL;
	config_head->off = true;
	wl_list_insert(&config->heads, &config_head->link);
	if (!head)
		config->failed = true;
#else
	// the only screen there is cannot be switched off
	(void)client;
	(void)head_resource;
	config->failed = true;
#endif
}

// the mode a head asks for, a custom size has to be one the framebuffer already offers
static struct mode *
wanted_mode(struct om_config_head *head)
{
	struct mode *mode;

	if (head->mode || !head->custom_width)
		return head->mode;
	wl_array_for_each(mode, &head->output->modes)
	{
		if (mode->width == head->custom_width && mode->height == head->custom_height)
			return mode;
	}
	return NULL;
}

#ifdef ENABLE_DRM
// what a game or an unconfirmed change in Settings did to the displays lasts as long as that program: how they were before
// it, and the client to watch
static struct {
	struct wl_client *client;
	struct wl_listener client_destroy;
	struct display_setup before;
} temporary;

static void
temporary_end(void)
{
	if (!temporary.client)
		return;
	wl_list_remove(&temporary.client_destroy.link);
	temporary.client = NULL;
}

// the client is half gone when this is told, so the switch waits for the event loop
static void
restore_setup(void *data)
{
	(void)data;
	// another client may have switched since, its own exit restores then
	if (!temporary.client)
		displays_apply(&temporary.before);
}

static void
handle_client_destroy(struct wl_listener *listener, void *data)
{
	(void)listener;
	(void)data;
	temporary_end();
	wl_event_loop_add_idle(swc.event_loop, restore_setup, NULL);
}

void
output_management_keep_mode(struct wl_client *client)
{
	if (temporary.client != client)
		return;
	temporary_end();
	displays_save();
}

static void
config_finish(struct wl_resource *resource, bool apply)
{
	struct om_config *config = wl_resource_get_user_data(resource);
	struct wl_client *client = wl_resource_get_client(resource);
	struct display_setup before, setup;
	struct om_config_head *head;
	bool ok = !config->failed;

	if (config->used) {
		wl_resource_post_error(resource, ZWLR_OUTPUT_CONFIGURATION_V1_ERROR_ALREADY_USED, "configuration already used");
		return;
	}
	config->used = true;
	if (config->serial != om.serial) {
		zwlr_output_configuration_v1_send_cancelled(resource);
		return;
	}
	displays_current(&before);
	setup = before;
	wl_list_for_each(head, &config->heads, link)
	{
		struct display_state *d = head->output ? displays_find(&setup, head->output) : NULL;
		struct mode *mode = d ? wanted_mode(head) : NULL;

		if (!d || ((head->mode || head->custom_width) && !mode)) {
			ok = false;
			continue;
		}
		d->on = !head->off;
		if (mode)
			d->width = mode->width, d->height = mode->height, d->refresh = mode->refresh;
		if (head->placed)
			d->x = head->x, d->y = head->y;
		if (head->turned)
			d->transform = head->transform;
		if (head->scale > 0)
			d->scale = head->scale;
	}
	if (ok && apply) {
		if (window_position_modes_are_temporary(client)) {
			if (temporary.client != client) {
				if (!temporary.client)
					temporary.before = before;
				temporary_end();
				temporary.client = client;
				temporary.client_destroy.notify = handle_client_destroy;
				wl_client_add_destroy_listener(client, &temporary.client_destroy);
			}
		} else {
			temporary_end();
		}
		ok = displays_apply(&setup);
	}
	if (ok)
		zwlr_output_configuration_v1_send_succeeded(resource);
	else
		zwlr_output_configuration_v1_send_failed(resource);
}
#else
// a game's display mode lasts as long as the game: the mode from before it, and the client to watch
static struct {
	struct wl_client *client;
	struct wl_listener client_destroy;
	struct screen *screen;
	struct mode before;
} temporary;

static void
temporary_end(void)
{
	if (!temporary.client)
		return;
	wl_list_remove(&temporary.client_destroy.link);
	temporary.client = NULL;
}

// the client is half gone when this is told, so the switch waits for the event loop
static void
restore_mode(void *data)
{
	struct output *output;
	struct mode *mode;
	struct screen *screen;

	(void)data;
	// another client may have switched since, its own exit restores then
	if (temporary.client)
		return;
	wl_list_for_each(screen, &swc.screens, link)
	{
		if (screen != temporary.screen || !(output = screen_output(screen)))
			continue;
		wl_array_for_each(mode, &output->modes)
		{
			if (mode_equal(mode, &temporary.before)) {
				screen_set_mode(screen, mode);
				return;
			}
		}
	}
}

static void
handle_client_destroy(struct wl_listener *listener, void *data)
{
	(void)listener;
	(void)data;
	temporary_end();
	wl_event_loop_add_idle(swc.event_loop, restore_mode, NULL);
}

// before is the mode the screen had until this client's switch to now
static void
mode_switched(struct wl_client *client, struct screen *screen, const struct mode *before, const struct mode *now)
{
	if (temporary.client && temporary.screen == screen)
		before = &temporary.before;
	if (!window_position_modes_are_temporary(client) || mode_equal(before, now)) {
		temporary_end();
		return;
	}
	temporary.before = *before;
	temporary.screen = screen;
	temporary_end();
	temporary.client = client;
	temporary.client_destroy.notify = handle_client_destroy;
	wl_client_add_destroy_listener(client, &temporary.client_destroy);
}

void
output_management_keep_mode(struct wl_client *client)
{
	if (temporary.client == client)
		temporary_end();
}

static void
config_finish(struct wl_resource *resource, bool apply)
{
	struct om_config *config = wl_resource_get_user_data(resource);
	struct om_config_head *head;
	bool ok = !config->failed;

	if (config->used) {
		wl_resource_post_error(resource, ZWLR_OUTPUT_CONFIGURATION_V1_ERROR_ALREADY_USED, "configuration already used");
		return;
	}
	config->used = true;
	if (config->serial != om.serial) {
		zwlr_output_configuration_v1_send_cancelled(resource);
		return;
	}
	wl_list_for_each(head, &config->heads, link)
	{
		if (!head->output || ((head->mode || head->custom_width) && !wanted_mode(head)))
			ok = false;
	}
	if (ok && apply) {
		wl_list_for_each(head, &config->heads, link)
		{
			struct mode *mode = wanted_mode(head);
			struct screen *screen = head->output->screen;
			struct mode before = screen->planes.primary.mode;

			if (!mode || mode_equal(mode, &before))
				continue;
			if (screen_set_mode(screen, mode))
				mode_switched(wl_resource_get_client(resource), screen, &before, mode);
			else
				ok = false;
		}
	}
	if (ok)
		zwlr_output_configuration_v1_send_succeeded(resource);
	else
		zwlr_output_configuration_v1_send_failed(resource);
}
#endif

static void
config_apply(struct wl_client *client, struct wl_resource *resource)
{
	(void)client;
	config_finish(resource, true);
}

static void
config_test(struct wl_client *client, struct wl_resource *resource)
{
	(void)client;
	config_finish(resource, false);
}

static const struct zwlr_output_configuration_v1_interface config_impl = {
    .enable_head = config_enable_head,
    .disable_head = config_disable_head,
    .apply = config_apply,
    .test = config_test,
    .destroy = resource_destroy,
};

#pragma mark manager

static void
manager_create_configuration(struct wl_client *client, struct wl_resource *resource, uint32_t id, uint32_t serial)
{
	struct om_config *config = calloc(1, sizeof(*config));

	if (!config) {
		wl_client_post_no_memory(client);
		return;
	}
	config->resource = wl_resource_create(client, &zwlr_output_configuration_v1_interface,
	                                      wl_resource_get_version(resource), id);
	if (!config->resource) {
		free(config);
		wl_client_post_no_memory(client);
		return;
	}
	config->serial = serial;
	wl_list_init(&config->heads);
	wl_resource_set_implementation(config->resource, &config_impl, config, &config_destroyed);
}

static void
manager_stop(struct wl_client *client, struct wl_resource *resource)
{
	(void)client;
	zwlr_output_manager_v1_send_finished(resource);
	wl_resource_destroy(resource);
}

static const struct zwlr_output_manager_v1_interface manager_impl = {
    .create_configuration = manager_create_configuration,
    .stop = manager_stop,
};

static void
manager_destroyed(struct wl_resource *resource)
{
	struct om_client *client = wl_resource_get_user_data(resource);
	struct om_head *head, *next;

	wl_list_for_each_safe(head, next, &client->heads, link)
	{
		wl_resource_set_user_data(head->resource, NULL);
		wl_array_release(&head->modes);
		wl_list_remove(&head->link);
		free(head);
	}
	wl_list_remove(&client->link);
	free(client);
}

static void
bind_manager(struct wl_client *wl, void *data, uint32_t version, uint32_t id)
{
	struct om_client *client = calloc(1, sizeof(*client));
	struct screen *screen;

	(void)data;
	if (!client) {
		wl_client_post_no_memory(wl);
		return;
	}
	client->resource = wl_resource_create(wl, &zwlr_output_manager_v1_interface, version, id);
	if (!client->resource) {
		free(client);
		wl_client_post_no_memory(wl);
		return;
	}
	wl_list_init(&client->heads);
	wl_list_insert(&om.clients, &client->link);
	wl_resource_set_implementation(client->resource, &manager_impl, client, &manager_destroyed);
	wl_list_for_each(screen, &swc.screens, link)
	{
		struct output *output = screen_output(screen);

		if (output)
			send_head(client, output);
	}
#ifdef ENABLE_DRM
	struct output *off;

	wl_list_for_each(off, &drm_displays_off, off_link)
		send_head(client, off);
#endif
	zwlr_output_manager_v1_send_done(client->resource, om.serial);
}

bool
output_management_create(struct wl_display *display)
{
	wl_list_init(&om.clients);
	om.serial = 1;
	om.global = wl_global_create(display, &zwlr_output_manager_v1_interface, 4, NULL, &bind_manager);
	return om.global != NULL;
}

void
output_management_changed(void)
{
	struct om_client *client;
	struct om_head *head;

	if (!om.global)
		return;
	om.serial++;
	wl_list_for_each(client, &om.clients, link)
	{
		wl_list_for_each(head, &client->heads, link)
			send_head_state(head);
		zwlr_output_manager_v1_send_done(client->resource, om.serial);
	}
}

void
output_management_output_added(struct output *output)
{
	struct om_client *client;

	if (!om.global)
		return;
	wl_list_for_each(client, &om.clients, link)
		send_head(client, output);
}

// open configurations are cancelled by the new serial that follows
void
output_management_output_removed(struct output *output)
{
	struct om_client *client;
	struct om_head *head, *next;

#ifndef ENABLE_DRM
	if (temporary.screen == output->screen) {
		temporary_end();
		temporary.screen = NULL;
	}
#endif
	if (!om.global)
		return;
	wl_list_for_each(client, &om.clients, link)
	{
		wl_list_for_each_safe(head, next, &client->heads, link)
		{
			struct wl_resource **mode;

			if (head->output != output)
				continue;
			wl_array_for_each(mode, &head->modes)
				if (*mode)
					zwlr_output_mode_v1_send_finished(*mode);
			zwlr_output_head_v1_send_finished(head->resource);
			wl_resource_set_user_data(head->resource, NULL);
			head_free(head);
		}
	}
}
