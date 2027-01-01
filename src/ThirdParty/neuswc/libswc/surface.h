/* swc: surface.h
 *
 * Copyright (c) 2013 Michael Forney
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

#ifndef SWC_SURFACE_H
#define SWC_SURFACE_H

#include "syncobj.h"
#include "view.h"

#include <pixman.h>
#include <wayland-server.h>
#include <pixman.h>
#include <wld/wld.h>

struct subsurface;

enum {
	SURFACE_COMMIT_ATTACH = (1 << 0),
	SURFACE_COMMIT_DAMAGE = (1 << 1),
	SURFACE_COMMIT_OPAQUE = (1 << 2),
	SURFACE_COMMIT_INPUT = (1 << 3),
	SURFACE_COMMIT_FRAME = (1 << 4),
	SURFACE_COMMIT_BLUR = (1 << 5),
	SURFACE_COMMIT_BLUR_RADIUS = (1 << 7),
	SURFACE_COMMIT_SCALE = (1 << 6),
	SURFACE_COMMIT_TEARING = (1 << 8),
	SURFACE_COMMIT_ALPHA = (1 << 9)
};

// how a buffer's pixels are laid out over the surface: wl_surface.set_buffer_scale and wp_viewport
struct surface_scale {
	int32_t buffer;
	// what is shown of the buffer, width 0 for all of it
	float x, y, width, height;
	// the surface's size, 0 for that of what is shown
	int32_t to_width, to_height;
};

struct surface_state {
	struct wld_buffer *buffer;
	struct wl_resource *buffer_resource;
	struct wl_listener buffer_destroy_listener;

	/* The region that needs to be repainted. */
	pixman_region32_t damage;

	/* The region that is opaque. */
	pixman_region32_t opaque;

	/* The region that accepts input. */
	pixman_region32_t input;

	// the region whose background the compositor blurs, from ext-background-effect-v1
	pixman_region32_t blur;
	// the corners of the rectangle around it, from pd-window-position-v1
	uint32_t blur_radius;

	struct surface_scale scale;

	// frames are wanted on the display at once, from wp-tearing-control-v1
	bool tearing;
	// how much it is faded, UINT32_MAX is all, from wp-alpha-modifier-v1
	uint32_t faded;

	// reached once buffer is not needed here any more
	struct sync_point release;

	struct wl_list frame_callbacks;

	/* subsurface order; double-buffered with surface state. */
	struct wl_list subsurfaces_below;
	struct wl_list subsurfaces_above;
};

struct surface_pending {
	struct surface_state state;
	uint32_t commit;
	int32_t x, y;
	// damage in the buffer's pixels, which mean something once its scale is known
	pixman_region32_t buffer_damage;
	// the buffer is drawn once this is reached
	struct sync_point acquire;
};

struct surface {
	struct wl_resource *resource;
	struct {
		struct wl_signal commit;
	} signal;

	struct surface_state state;

	struct surface_pending pending;
	// commits whose buffer, or that of one before them, is not drawn yet: struct waiting_commit, the oldest first
	struct wl_list waiting;
	// of the commit being put together, pending can hold several of a synchronized subsurface
	struct {
		struct wl_resource *sync;
		struct sync_point acquire, release;
		bool attached;
	} next;

	struct view *view;
	struct view_handler view_handler;
	struct wl_resource *role;
	struct wl_listener role_destroy_listener;

	struct subsurface *subsurface;
	struct wl_list subsurfaces;
	bool has_window_geometry;
	int32_t window_x, window_y;
	int32_t window_width, window_height;
	bool window_geometry_applied;
	// an Android program's: only a part of it is the window, see android.c. Until when it may become larger
	bool cut;
	uint32_t cut_until;
	// the size Android was asked for last, whenever it comes, and whether that is the whole of a display
	int32_t cut_width, cut_height;
	bool cut_full;
};

struct surface *
surface_new(struct wl_client *client, uint32_t version, uint32_t id);
void
surface_set_view(struct surface *surface, struct view *view);
bool
surface_set_role(struct surface *surface, struct wl_resource *role);
// the size of the surface's picture in the units windows are placed in, and where its buffer's pixels are in it
void
surface_content(struct surface *surface, uint32_t *width, uint32_t *height, struct wld_source *source);
bool
surface_has_buffer(struct surface *surface);
void
surface_commit_pending(struct surface *surface);

#endif
