#include "fractional_scale.h"
#include "compositor.h"
#include "internal.h"
#include "pd_decoration.h"
#include "screen.h"
#include "surface.h"
#include "util.h"
#include "view.h"

#include "fractional-scale-v1-server-protocol.h"
#include <math.h>
#include <stdlib.h>

/* wp_fractional_scale_v1: the scale a program should draw a surface at to be as sharp as the display is, in 120ths.
 * It shows the result at the right size with wp_viewporter. */
struct fractional_scale {
	struct wl_resource *resource;
	struct surface *surface;
	struct wl_listener surface_destroy;
	uint32_t told;
	struct wl_list link;
};

static struct wl_list scales = { &scales, &scales };

float
fractional_scale_of(struct compositor_view *view)
{
	struct screen *screen;
	float scale = 0;

	wl_list_for_each(screen, &swc.screens, link)
		if (view->base.screens & screen_mask(screen))
			scale = MAX(scale, screen->scale);
	return scale;
}

static void
tell(struct fractional_scale *fractional)
{
	uint32_t screens = fractional->surface && fractional->surface->view ? fractional->surface->view->screens : 0;
	struct screen *screen;
	float scale = 0;
	uint32_t value;

	if (!fractional->surface || wl_list_empty(&swc.screens))
		return;
	wl_list_for_each(screen, &swc.screens, link)
		if (screens & screen_mask(screen))
			scale = MAX(scale, screen->scale);
	// not on a display yet, most likely about to open on the main one
	if (scale == 0) {
		if (fractional->told)
			return;
		screen = wl_container_of(swc.screens.next, screen, link);
		scale = screen->scale;
	}
	value = (uint32_t)lroundf(scale * 120);
	if (value == fractional->told)
		return;
	fractional->told = value;
	wp_fractional_scale_v1_send_preferred_scale(fractional->resource, value);
}

void
fractional_scale_update(struct surface *surface)
{
	struct fractional_scale *fractional;

	wl_list_for_each(fractional, &scales, link)
		if (fractional->surface == surface)
			tell(fractional);
}

void
fractional_scale_update_all(void)
{
	struct fractional_scale *fractional;

	wl_list_for_each(fractional, &scales, link)
		tell(fractional);
	pd_decoration_scales_changed();
}

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct fractional_scale *fractional = wl_container_of(listener, fractional, surface_destroy);

	(void)data;
	fractional->surface = NULL;
}

static void
destroy(struct wl_client *client, struct wl_resource *resource)
{
	(void)client;
	wl_resource_destroy(resource);
}

static void
destroyed(struct wl_resource *resource)
{
	struct fractional_scale *fractional = wl_resource_get_user_data(resource);

	if (fractional->surface)
		wl_list_remove(&fractional->surface_destroy.link);
	wl_list_remove(&fractional->link);
	free(fractional);
}

static const struct wp_fractional_scale_v1_interface scale_impl = {
	.destroy = destroy,
};

static void
get_fractional_scale(struct wl_client *client, struct wl_resource *manager, uint32_t id, struct wl_resource *surface_resource)
{
	struct surface *surface = wl_resource_get_user_data(surface_resource);
	struct fractional_scale *fractional;

	wl_list_for_each(fractional, &scales, link) {
		if (fractional->surface == surface) {
			wl_resource_post_error(manager, WP_FRACTIONAL_SCALE_MANAGER_V1_ERROR_FRACTIONAL_SCALE_EXISTS,
			                       "the surface already has a fractional scale");
			return;
		}
	}
	fractional = calloc(1, sizeof(*fractional));
	if (!fractional || !(fractional->resource = wl_resource_create(client, &wp_fractional_scale_v1_interface,
	                                                               wl_resource_get_version(manager), id))) {
		free(fractional);
		wl_client_post_no_memory(client);
		return;
	}
	fractional->surface = surface;
	fractional->surface_destroy.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface_resource, &fractional->surface_destroy);
	wl_list_insert(&scales, &fractional->link);
	wl_resource_set_implementation(fractional->resource, &scale_impl, fractional, destroyed);
	tell(fractional);
}

static const struct wp_fractional_scale_manager_v1_interface manager_impl = {
	.destroy = destroy,
	.get_fractional_scale = get_fractional_scale,
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &wp_fractional_scale_manager_v1_interface, version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

struct wl_global *
fractional_scale_create(struct wl_display *display)
{
	return wl_global_create(display, &wp_fractional_scale_manager_v1_interface, 1, NULL, bind_manager);
}
