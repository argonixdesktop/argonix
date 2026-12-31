/* swc: libswc/plane.h
 *
 * Copyright (c) 2019 Michael Forney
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

#ifndef SWC_PLANE_H
#define SWC_PLANE_H

#include "plane.h"
#include "view.h"

#include <wayland-server.h>

// how the pointer's place on the desktop becomes the cursor's on a display
struct cursor_place {
	double x, y, scale;
	int32_t hot_x, hot_y, width, height;
	uint32_t transform, display_width, display_height;
};

// what goes to the display belongs to the mouse thread too, see mouse.h: everything but view.buffer, x, y, own and pixels
struct plane {
	struct view view;
	struct screen *screen;
	struct drm_card *card;
	uint32_t id, fb;
	// its corner on the display, in the display's pixels, for where the main thread has the pointer
	int32_t x, y;
	// and where the cursor is by now
	int32_t at_x, at_y;
	struct cursor_place place;
	// it has to go to the display even if it did not move, and it was last left out for the startup picture
	bool changed, held;
	struct wl_list mouse_link;
	// the cursor for a display that is scaled or turned, made when one is
	struct wld_buffer *own;
	// what is in it
	uint32_t *pixels;
	// it goes out with the next frame: it is not on the display yet as it is here, and it is on the display at all
	bool dirty, shown;
	// the driver has no plane for the cursor, only the older calls for one. id is 0 then, handle is the buffer it shows
	bool legacy;
	uint32_t handle;
	// the older calls take the picture apart from the place: it has to be given again
	bool redraw;
	uint32_t properties[12];
	int type;
	uint32_t possible_crtcs;
	struct wl_listener swc_listener;
	struct wl_list link;
};

struct plane *
plane_new(struct drm_card *card, uint32_t id);
// a cursor for a CRTC whose driver has no cursor plane, NULL when it has no cursor at all
struct plane *
plane_new_legacy(struct drm_card *card, uint32_t crtc, int crtc_index);
// takes the cursor off the display
void
plane_hide(struct plane *plane, uint32_t crtc);
void
plane_destroy(struct plane *plane);
// the cursor's corner on the display when the pointer is there
void
cursor_corner(const struct cursor_place *place, wl_fixed_t x, wl_fixed_t y, int32_t *left, int32_t *top);
// where the cursor goes from now on, for the pointer there
void
plane_place(struct plane *plane, const struct cursor_place *place, wl_fixed_t x, wl_fixed_t y);
// the mouse moved. With the lock held
void
plane_follow(struct plane *plane);
// adds what is new about it to a commit, false when there is nothing
struct _drmModeAtomicReq;
bool
plane_commit(struct plane *plane, struct _drmModeAtomicReq *request);

#endif
