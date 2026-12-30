/* swc: libswc/screen.h
 *
 * Copyright (c) 2013, 2014 Michael Forney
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

#ifndef SWC_SCREEN_H
#define SWC_SCREEN_H

#include "primary_plane.h"
#include "swc.h"

#include <wayland-util.h>

struct output;
struct pixman_region32;

struct screen_modifier {
	/**
	 * Takes the screen geometry and sets 'usable' to the usable region of the
	 * screen. 'usable' is an already initialized pixman region.
	 */
	void (*modify)(struct screen_modifier *modifier,
	               const struct swc_rectangle *geometry,
	               struct pixman_region32 *usable);

	struct wl_list link;
};

struct screen {
	struct swc_screen base;
	const struct swc_screen_handler *handler;
	void *handler_data;

	struct wl_signal destroy_signal;
	uint8_t id;
	// its display was unplugged, and it goes unless it is the last
	bool gone;
	// pixels to a unit of base.geometry, and the way the display is mounted: a wl_output transform without a flip
	float scale;
	int transform;
	// where it is meant to be, base.geometry has where it is
	bool placed;
	int32_t place_x, place_y;
#ifdef ENABLE_DRM
	struct drm_card *card;
	uint32_t crtc;
	// the CRTC's place in its card's list
	uint8_t crtc_index;
#endif

	struct {
		struct primary_plane primary;
		struct plane *cursor;
	} planes;

	struct wl_global *global;
	struct wl_list resources;

	struct wl_list outputs;
	struct wl_list modifiers;
	struct wl_list link;
};

bool
screens_initialize(void);
void
screens_finalize(void);

#ifdef ENABLE_DRM
struct screen *
screen_new(struct drm_card *card, uint32_t crtc, struct output *output, struct plane *cursor_plane);
#else
struct screen *
screen_new(struct output *output);
#endif
void
screen_destroy(struct screen *screen);

static inline uint32_t
screen_mask(struct screen *screen)
{
	return 1u << screen->id;
}

void
screen_update_usable_geometry(struct screen *screen);
struct mode;
bool
screen_set_mode(struct screen *screen, const struct mode *mode);
void
screens_update_pointer_region(void);

// the size of the upright picture a screen shows, in the display's pixels
void
screen_pixels(struct screen *screen, uint32_t *width, uint32_t *height);
// a box in units from the screen's top left, in the display's own pixels, which run its own way when it is turned
struct pixman_box32;
void
screen_box_to_display(struct screen *screen, struct pixman_box32 *box);
// a point from 0 to 1 across the display's own picture, such as a touch, in the space the screens are in
void
screen_point_from_display(struct screen *screen, double *x, double *y);
// the built-in display, or the main one
struct screen *
screen_built_in(void);

// how one display is to be set up. The one at 0, 0 becomes the main one
struct screen_change {
	struct screen *screen;
	struct mode *mode;
	float scale;
	int transform;
	int32_t x, y;
};
bool
screens_configure(const struct screen_change *changes, int count);

// a display plugged in or out while running
void
screen_added(struct screen *screen);
void
screen_remove(struct screen *screen);
// takes a global from clients that may be asking for it right now, their request finds no data then
void
retire_global(struct wl_global *global);

#endif
