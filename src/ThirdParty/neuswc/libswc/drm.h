#ifndef SWC_DRM_H
#define SWC_DRM_H

#include "backend.h"

#include <stdbool.h>
#include <stdint.h>
#include <wayland-util.h>

struct wld_buffer;

struct drm_handler {
	void (*page_flip)(struct drm_handler *handler, uint32_t time);
};

// a card with displays on it
struct drm_card {
	// in swc.drm->cards, the main one first
	struct wl_list link;
	char path[64];
	int fd;
	// the same device for its buffers, which can outlive its time in the list
	int buffers_fd;
	uint32_t cursor_w, cursor_h;
	// the cursor goes to the display together with the frames, see primary_plane.c
	bool cursor_with_frames;
	struct wld_context *context;
	// of a card that is not the main one: its render node, NULL when it has none, and whether the display took a buffer it
	// fetches its frames into, 0 not tried yet, 1 yes, -1 no
	char *render_node;
	int fetches;
	struct wl_event_source *source;
	// cursor planes no screen uses
	struct wl_list free_planes;
};

struct swc_drm {
	struct swc_backend backend;
	struct wl_list cards;
	// the card whose GPU draws, unless another was asked for. The others show what is brought to them, and are open only
	// while a display hangs on them so that they can sleep. fd and context are the main one's
	struct drm_card *main;
	int fd;
	struct wld_context *context;
	struct wld_renderer *renderer;
};

bool
drm_initialize(void);
void
drm_finalize(void);

// with ARGON_KEEP_PICTURE the displays go on showing the last picture when we are gone, until the next compositor has one
void
drm_keep_picture(void);

bool
drm_create_screens(struct wl_list *screens);
uint32_t
drm_get_framebuffer(struct drm_card *card, struct wld_buffer *buffer);
// chooses how the frames another GPU draws get to this card's next buffers. True when the card fetches them by itself
bool
drm_choose_way(struct drm_card *card);
bool
drm_still_fetches(struct drm_card *card);

struct screen;
struct output;
// displays that are plugged in and switched off, struct output by off_link. They have no screen
extern struct wl_list drm_displays_off;
bool
drm_switch_off(struct screen *screen);
struct screen *
drm_switch_on(struct output *output);
// a display on another connector has this name already
bool
drm_name_taken(const char *name, const struct drm_card *card, uint32_t connector);
// screens follow the displays plugged in and out from now on
void
drm_watch_displays(void);
bool
drm_wait(int milliseconds);
// its display and its cursor plane are free for another screen
void
drm_release_screen(struct screen *screen);

#endif
