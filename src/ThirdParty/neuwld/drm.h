/* wld: drm.h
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

#ifndef WLD_DRM_H
#define WLD_DRM_H

#include <stdbool.h>
#include <stdint.h>

#define WLD_DRM_ID (0x02 << 24)

enum wld_drm_object_type {
	WLD_DRM_OBJECT_HANDLE = WLD_DRM_ID,
	WLD_DRM_OBJECT_PRIME_FD,
	// ptr to the uint64_t DRM format modifier of a buffer that has a layout of its own, linear ones have no such object
	WLD_DRM_OBJECT_MODIFIER,
	// ptr to the memory the display reads, of a mapped buffer for WLD_DRM_SCANOUT_FOREIGN and no other. NULL while it is not mapped
	WLD_DRM_OBJECT_MEMORY,
	// ptr to the render node of the card that fetches the frames, of a buffer for WLD_DRM_SCANOUT_FETCHED and no other
	WLD_DRM_OBJECT_FETCHED_BY,
};

enum wld_drm_flags {
	WLD_DRM_FLAG_SCANOUT = 0x1,
	WLD_DRM_FLAG_TILED = 0x2
};

/**
 * Create a new WLD context from an opened DRM device file descriptor.
 */
struct wld_context *wld_drm_create_context(int fd);

bool wld_drm_is_dumb(struct wld_context *context);

// where the display's buffers come from. The CPU draws into dumb ones. A driver need not show what a GPU drew into one:
// virtio-gpu copies the CPU's side of it over that at every flip
enum wld_drm_scanout {
	WLD_DRM_SCANOUT_CPU,
	// for another GPU than the display's: linear
	WLD_DRM_SCANOUT_LINEAR,
	// in the layout the display's own GPU likes best
	WLD_DRM_SCANOUT_GPU,
	// of another card than the one that draws, which often cannot reach it: the CPU brings the frames over
	WLD_DRM_SCANOUT_FOREIGN,
	// of such a card too, which fetches the frames by itself. Ask wld_gl_fetches first
	WLD_DRM_SCANOUT_FETCHED,
};

// for the buffers made from now on. False when the context cannot, nothing changed then
bool wld_drm_set_scanout(struct wld_context *context, enum wld_drm_scanout kind);

#endif
