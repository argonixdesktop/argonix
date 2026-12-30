/* swc: libswc/xdg_output.c
 *
 * Copyright (c) 2026 sewn <sewn@disroot.org>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "xdg_output.h"
#include "output.h"
#include "screen.h"
#include "util.h"
#ifdef ENABLE_XWAYLAND
#include "xwm.h"
#endif
#include "xdg_output.h"
#include <stdlib.h>

#include "xdg-output-unstable-v1-server-protocol.h"

static const struct zxdg_output_v1_interface output_impl = {
	.destroy = destroy_resource,
};

// clients keep these, and hear when the display moves or changes size
struct entry {
	struct wl_resource *resource;
	struct output *output;
	struct wl_list link;
};

static struct wl_list entries = { &entries, &entries };

static void
destroyed(struct wl_resource *resource)
{
	struct entry *entry = wl_resource_get_user_data(resource);

	wl_list_remove(&entry->link);
	free(entry);
}

static void
send_place(struct entry *entry)
{
	const struct swc_rectangle *geom = &entry->output->screen->base.geometry;
	int32_t x = geom->x, y = geom->y;

#ifdef ENABLE_XWAYLAND
	xwm_to_x11(wl_resource_get_client(entry->resource), &x, &y);
#endif
	zxdg_output_v1_send_logical_position(entry->resource, x, y);
	zxdg_output_v1_send_logical_size(entry->resource, (int32_t)geom->width, (int32_t)geom->height);
}

void
xdg_output_send_current(struct wl_resource *wl_output, struct output *output)
{
	struct entry *entry;

	wl_list_for_each(entry, &entries, link) {
		if (entry->output != output || wl_resource_get_client(entry->resource) != wl_resource_get_client(wl_output))
			continue;
		send_place(entry);
		if (wl_resource_get_version(entry->resource) < 3)
			zxdg_output_v1_send_done(entry->resource);
	}
}

void
xdg_output_forget(struct output *output)
{
	struct entry *entry;

	wl_list_for_each(entry, &entries, link)
		if (entry->output == output)
			entry->output = NULL;
}

static void
get_output(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *output_resource)
{
	struct output *output =
	    wl_resource_get_user_data(output_resource);
	struct wl_resource *wl_output_resource;
	struct entry *entry;

	resource = wl_resource_create(client, &zxdg_output_v1_interface, wl_resource_get_version(resource), id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}

	entry = calloc(1, sizeof(*entry));
	if (!entry) {
		wl_client_post_no_memory(client);
		return;
	}
	entry->resource = resource;
	entry->output = output;
	wl_list_insert(&entries, &entry->link);
	wl_resource_set_implementation(resource, &output_impl, entry, &destroyed);
	if (!output)
		return;
	send_place(entry);
	if (wl_resource_get_version(resource) >= 2) {
		zxdg_output_v1_send_name(resource, output->name);
		zxdg_output_v1_send_description(resource, output->name);
	}
	// version 3 leaves it to wl_output's
	if (wl_resource_get_version(resource) < 3)
		zxdg_output_v1_send_done(resource);

	wl_output_resource =
	    wl_resource_find_for_client(&output->resources, client);
	if (wl_output_resource && wl_resource_get_version(wl_output_resource) >= 2) {
		wl_output_send_done(wl_output_resource);
	}
}

static const struct zxdg_output_manager_v1_interface output_manager_impl = {
	.destroy = destroy_resource,
	.get_xdg_output = get_output,
};

static void
bind_output_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource;

	resource = wl_resource_create(client, &zxdg_output_manager_v1_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &output_manager_impl, NULL, NULL);
}

struct wl_global *
xdg_output_manager_create(struct wl_display *display)
{
	return wl_global_create(display, &zxdg_output_manager_v1_interface, 3, NULL, &bind_output_manager);
}
