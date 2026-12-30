#ifndef SWC_OUTPUT_H
#define SWC_OUTPUT_H

#include <pixman.h>
#include <stdint.h>
#include <wayland-util.h>
#ifdef ENABLE_DRM
#include <xf86drmMode.h>
#endif

struct wl_display;
struct drm_card;

struct output {
	struct wl_resource *resource;
	struct screen *screen;

	char name[24];
	/* The physical dimensions (in mm) of this output */
	uint32_t physical_width, physical_height;
	/* wl_output subpixel order, 0 unknown */
	uint32_t subpixel;

	struct wl_array modes;
	struct mode *preferred_mode;

	pixman_region32_t current_damage, previous_damage;

#ifdef ENABLE_DRM
	/* The DRM connector corresponding to this output */
	uint32_t connector;
	struct drm_card *card;
#endif
	// what the display says it is: a name for people, and one that tells it from others, both empty when it says nothing
	char model[16], identity[48];
	// link in the list of displays that are switched off, those have no screen
	struct wl_list off_link;

	struct wl_global *global;
	struct wl_list resources;
	struct wl_list link;
};

#ifdef ENABLE_DRM
// one that is not shown to clients is for a display that is switched off
struct output *
output_new(struct drm_card *card, drmModeConnector *connector, bool shown);
#endif
struct output *
output_new_fb_modes(const struct mode *modes, int count, int preferred, const char *name);
bool
output_built_in(const struct output *output);
void
output_send_current(struct output *output);
struct output *
output_new_fb(uint32_t width, uint32_t height, const char *name);
void
output_destroy(struct output *output);

#endif
