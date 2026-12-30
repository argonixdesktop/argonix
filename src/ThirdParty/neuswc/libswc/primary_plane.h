/* swc: libswc/primary_plane.h
 *
 * Copyright (c) 2013, 2016 Michael Forney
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

#ifndef SWC_PRIMARY_PLANE_H
#define SWC_PRIMARY_PLANE_H

#include "mode.h"
#include "view.h"
#ifdef ENABLE_DRM
#include "drm.h"
#endif

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server.h>

// with DRM the mouse thread hands it frames too, see mouse.h: all but view, connectors, tear and fence are used with the lock held
struct primary_plane {
#ifdef ENABLE_DRM
	struct drm_card *card;
	uint32_t crtc;
	drmModeCrtcPtr original_crtc_state;
#endif
	struct mode mode;
	struct view view;
#ifdef ENABLE_DRM
	struct wl_array connectors;
	bool need_modeset;
	// the next frame may go out at once, in the middle of a refresh
	bool tear;
	// the driver would not, not asked again before the next mode
	bool tear_refused;
	struct drm_handler drm_handler;
	// with cursor_with_frames: the plane frames go to, 0 until the first is shown, and its property for them
	uint32_t id, fb_property;
	// a commit is under way, and it had a frame and not just the cursor
	bool busy, with_frame;
	// the frame that waits: for the commit before, or for the GPU to finish it
	uint32_t next_fb;
	// given along with the next frame, a sync file or -1
	int fence;
	int waiting_fence;
	struct wl_event_source *fence_source, *cursor_timer;
	bool cursor_timed;
	// in milliseconds
	double last_flip, fence_since;
	// what the main thread has yet to hear: a frame is shown and when, one was not, the session is not ours any more
	bool told_frame, told_failed, told_inactive;
	uint32_t frame_time;
#endif
	struct wl_listener swc_listener;
};

#ifdef ENABLE_DRM
bool
primary_plane_initialize(struct primary_plane *plane, struct drm_card *card, uint32_t crtc,
                         struct mode *mode, uint32_t *connectors,
                         uint32_t num_connectors);
#else
bool
primary_plane_initialize(struct primary_plane *plane, struct mode *mode);
#endif
void
primary_plane_finalize(struct primary_plane *plane);
#ifdef ENABLE_DRM
// the cursor on this display has to be shown anew. It goes along with the next frame, or alone when none comes in time
void
primary_plane_cursor_changed(struct primary_plane *plane);
// on the main thread: hears what became of the frames
void
primary_plane_told(struct primary_plane *plane);
#endif

#endif
