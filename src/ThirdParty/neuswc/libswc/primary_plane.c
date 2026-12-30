/* swc: primary_plane.c
 *
 * Copyright (c) 2013, 2014, 2016 Michael Forney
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

#include "primary_plane.h"
#include "compositor.h"
#include "event.h"
#ifdef ENABLE_DRM
#include "drm.h"
#else
#include "fb.h"
#endif
#include "internal.h"
#include "launch.h"
#include "mouse.h"
#include "plane.h"
#include "screen.h"
#include "util.h"

#ifdef ENABLE_DRM
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wld/drm.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#endif
#include <wld/wld.h>

static bool
update(struct view *view)
{
	return true;
}

#ifndef ENABLE_DRM
static void
send_frame(void *data)
{
	struct primary_plane *plane = data;

	view_frame(&plane->view, get_time());
}
#else
// these two are looked at without the lock too
static void
set_busy(struct primary_plane *plane, bool busy)
{
	__atomic_store_n(&plane->busy, busy, __ATOMIC_RELAXED);
}

static void
set_waiting(struct primary_plane *plane, int fence)
{
	__atomic_store_n(&plane->waiting_fence, fence, __ATOMIC_RELAXED);
}

static void
tell_frame(struct primary_plane *plane, uint32_t time)
{
	plane->told_frame = true;
	plane->frame_time = time;
	mouse_tell();
}

void
primary_plane_told(struct primary_plane *plane)
{
	bool frame, failed, inactive;
	uint32_t time;

	mouse_lock();
	frame = plane->told_frame, failed = plane->told_failed, inactive = plane->told_inactive;
	time = plane->frame_time;
	plane->told_frame = plane->told_failed = plane->told_inactive = false;
	mouse_unlock();
	if (inactive && swc.active)
		swc_deactivate();
	if (failed)
		compositor_damage_all();
	if (frame)
		view_frame(&plane->view, time);
}

static double
now_ms(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return now.tv_sec * 1000.0 + now.tv_nsec / 1e6;
}

static double
refresh_ms(const struct primary_plane *plane)
{
	const drmModeModeInfo *info = &plane->mode.info;

	return info->clock ? (double)info->htotal * info->vtotal / info->clock : 1000.0 / 60;
}

// the plane the display's frames are on, known once it shows one
static void
find_plane(struct primary_plane *plane)
{
	drmModePlaneRes *all = plane->id ? NULL : drmModeGetPlaneResources(plane->card->fd);

	for (uint32_t i = 0; all && i < all->count_planes && !plane->id; i++) {
		drmModePlane *one = drmModeGetPlane(plane->card->fd, all->planes[i]);
		drmModeObjectProperties *props = one && one->crtc_id == plane->crtc ?
		    drmModeObjectGetProperties(plane->card->fd, one->plane_id, DRM_MODE_OBJECT_PLANE) : NULL;
		bool primary = false;
		uint32_t fb_property = 0;

		for (uint32_t j = 0; props && j < props->count_props; j++) {
			drmModePropertyRes *prop = drmModeGetProperty(plane->card->fd, props->props[j]);

			if (prop && strcmp(prop->name, "type") == 0)
				primary = props->prop_values[j] == DRM_PLANE_TYPE_PRIMARY;
			else if (prop && strcmp(prop->name, "FB_ID") == 0)
				fb_property = prop->prop_id;
			drmModeFreeProperty(prop);
		}
		if (primary && fb_property) {
			plane->id = one->plane_id;
			plane->fb_property = fb_property;
		}
		drmModeFreeObjectProperties(props);
		drmModeFreePlane(one);
	}
	drmModeFreePlaneResources(all);
}

static int
set_mode(struct primary_plane *plane, uint32_t fb)
{
	int ret = drmModeSetCrtc(plane->card->fd, plane->crtc, fb, 0, 0,
	                         plane->connectors.data, plane->connectors.size / 4,
	                         &plane->mode.info);

	if (ret != 0) {
		ERROR("Could not set CRTC to next framebuffer: %s\n", strerror(-ret));
		return ret;
	}
	tell_frame(plane, get_time());
	plane->need_modeset = false;
	plane->tear_refused = false;
	if (plane->card->cursor_with_frames) {
		find_plane(plane);
		primary_plane_cursor_changed(plane);
	}
	return 0;
}

static int
flip(struct primary_plane *plane, uint32_t fb)
{
	static int trace = -1;
	bool tear = plane->tear && !plane->tear_refused;
	int ret = -1;

	if (trace < 0)
		trace = getenv("ARGON_GFX_TRACE") != NULL;
	if (tear) {
		ret = drmModePageFlip(plane->card->fd, plane->crtc, fb, DRM_MODE_PAGE_FLIP_EVENT | DRM_MODE_PAGE_FLIP_ASYNC,
		                      &plane->drm_handler);
		// what the driver cannot tear is shown at the refresh like any other frame
		if (ret < 0 && (errno == EINVAL || errno == EOPNOTSUPP)) {
			WARNING("The display's driver does not tear: %s\n", strerror(errno));
			plane->tear_refused = true;
		} else if (ret < 0) {
			ERROR("Page flip failed: %s\n", strerror(errno));
			return ret;
		}
	}
	if (trace)
		fprintf(stderr, "ARGON-GL flip %s\n", ret == 0 ? "at once" : tear ? "at the refresh, tearing refused" : "at the refresh");
	if (ret < 0)
		ret = drmModePageFlip(plane->card->fd, plane->crtc, fb,
		                      DRM_MODE_PAGE_FLIP_EVENT, &plane->drm_handler);
	if (ret < 0)
		ERROR("Page flip failed: %s\n", strerror(errno));
	return ret;
}

// The frame, the cursor or both in one commit that nothing waits for. fb 0 is the cursor alone
static int
commit(struct primary_plane *plane, uint32_t fb)
{
	struct screen *screen = wl_container_of(plane, screen, planes.primary);
	struct plane *cursor = screen->planes.cursor;
	drmModeAtomicReq *request;
	bool with_cursor;
	int ret;

	// a frame that may tear goes out on its own, the cursor cannot
	if (fb && (!plane->id || (plane->tear && !plane->tear_refused))) {
		if ((ret = flip(plane, fb)) == 0)
			plane->with_frame = true, set_busy(plane, true);
		return ret;
	}
	if (!plane->id || !(request = drmModeAtomicAlloc()))
		return -ENOMEM;
	with_cursor = cursor && plane_commit(cursor, request);
	if (!fb && !with_cursor) {
		drmModeAtomicFree(request);
		return 0;
	}
	if (fb)
		drmModeAtomicAddProperty(request, plane->id, plane->fb_property, fb);
	ret = drmModeAtomicCommit(plane->card->fd, request, DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT, &plane->drm_handler);
	drmModeAtomicFree(request);
	if (ret == 0) {
		set_busy(plane, true);
		plane->with_frame = fb != 0;
		return 0;
	}
	if (ret == -EBUSY && with_cursor)
		cursor->dirty = true;
	if (!fb) {
		if (ret != -EBUSY && ret != -EACCES)
			ERROR("Could not move the cursor: %s\n", strerror(-ret));
		return ret;
	}
	// the frame matters more than whatever the driver has against the two together
	if ((ret = flip(plane, fb)) == 0)
		plane->with_frame = true, set_busy(plane, true);
	return ret;
}

// the waiting frame, now that nothing holds it up any more
static void
show_next(struct primary_plane *plane)
{
	uint32_t fb = plane->next_fb;
	int ret;

	plane->next_fb = 0;
	ret = plane->need_modeset ? set_mode(plane, fb) : commit(plane, fb);
	if (ret == 0)
		return;
	plane->told_inactive |= ret == -EACCES;
	plane->told_failed = true;
	// the compositor took it for shown, so it hears that it is over and starts again from a whole frame
	plane->need_modeset = true;
	tell_frame(plane, get_time());
}

static void
stop_waiting(struct primary_plane *plane)
{
	if (plane->fence_source)
		wl_event_source_remove(plane->fence_source);
	plane->fence_source = NULL;
	if (plane->waiting_fence >= 0)
		close(plane->waiting_fence);
	set_waiting(plane, -1);
}

static int
handle_fence(int fd, uint32_t mask, void *data)
{
	struct primary_plane *plane = data;

	(void)fd, (void)mask;
	stop_waiting(plane);
	if (!plane->busy)
		show_next(plane);
	return 0;
}

// Shortly before the display's next refresh, so a frame that comes until then takes the cursor along. One that came right
// after the cursor went out alone would have to wait a whole refresh
static void
time_cursor(struct primary_plane *plane)
{
	double refresh = refresh_ms(plane), lead = refresh / 3 < 4 ? refresh / 3 : 4;
	double since = fmod(now_ms() - plane->last_flip, refresh), delay = refresh - since - lead;

	// set once, a mouse that reports every millisecond would put it off for ever
	if (!plane->cursor_timer || plane->cursor_timed)
		return;
	plane->cursor_timed = true;
	wl_event_source_timer_update(plane->cursor_timer, delay < 1 ? 1 : (int)delay);
}

static int
handle_cursor_timer(void *data)
{
	struct primary_plane *plane = data;
	struct screen *screen = wl_container_of(plane, screen, planes.primary);

	plane->cursor_timed = false;
	// what is under way calls for the cursor when it is done
	if (!swc.active || plane->busy || plane->need_modeset || !screen->planes.cursor || !screen->planes.cursor->dirty)
		return 0;
	// the GPU may still make it, and only a frame that is late already must not hold up the cursor
	if (plane->waiting_fence >= 0 && now_ms() - plane->fence_since < refresh_ms(plane)) {
		time_cursor(plane);
		return 0;
	}
	if (commit(plane, 0) == -EBUSY)
		time_cursor(plane);
	return 0;
}

void
primary_plane_cursor_changed(struct primary_plane *plane)
{
	struct screen *screen = wl_container_of(plane, screen, planes.primary);

	if (!screen->planes.cursor || !screen->planes.cursor->dirty || plane->busy || plane->need_modeset)
		return;
	time_cursor(plane);
}
#endif

#ifdef ENABLE_DRM
static void
wait_for(int fence)
{
	struct pollfd done = { .fd = fence, .events = POLLIN };

	while (poll(&done, 1, 1000) < 0 && errno == EINTR);
	close(fence);
}

// with the lock held. fence is -1, or given to the plane
static int
present(struct primary_plane *plane, uint32_t fb, int fence)
{
	if (plane->need_modeset)
		return set_mode(plane, fb);
	if (!plane->card->cursor_with_frames)
		return flip(plane, fb);
	if (fence >= 0) {
		plane->fence_source = wl_event_loop_add_fd(mouse_loop(), fence, WL_EVENT_READABLE, &handle_fence, plane);
		if (!plane->fence_source) {
			close(fence);
			return -ENOMEM;
		}
		set_waiting(plane, fence);
		plane->fence_since = now_ms();
		plane->next_fb = fb;
		return 0;
	}
	if (plane->busy) {
		plane->next_fb = fb;
		return 0;
	}
	return commit(plane, fb);
}
#endif

static int
attach(struct view *view, struct wld_buffer *buffer)
{
	struct primary_plane *plane = wl_container_of(view, plane, view);
#ifdef ENABLE_DRM
	uint32_t fb = drm_get_framebuffer(plane->card, buffer);
	int fence = plane->fence, ret;
	bool now;

	plane->fence = -1;
	mouse_lock();
	now = plane->need_modeset || !plane->card->cursor_with_frames;
	mouse_unlock();
	// these two go to the display right here
	if (now && fence >= 0) {
		wait_for(fence);
		fence = -1;
	}
	mouse_lock();
	// the thread can have found out just now that the mode is to be set
	if (plane->need_modeset && fence >= 0) {
		wait_for(fence);
		fence = -1;
	}
	ret = present(plane, fb, fence);
	mouse_unlock();
	return ret;
#else
	if (!fb_present(buffer, view->geometry.x, view->geometry.y)) {
		return -1;
	}
	wl_event_loop_add_idle(swc.event_loop, &send_frame, plane);
	return 0;
#endif
}

static bool
move(struct view *view, int32_t x, int32_t y)
{
	view_set_position(view, x, y);
	return true;
}

static const struct view_impl view_impl = {
    .update = update,
    .attach = attach,
    .move = move,
};

#ifdef ENABLE_DRM
static void
handle_page_flip(struct drm_handler *handler, uint32_t time)
{
	struct primary_plane *plane = wl_container_of(handler, plane, drm_handler);
	bool with_frame = plane->with_frame || !plane->card->cursor_with_frames;

	plane->with_frame = false;
	set_busy(plane, false);
	plane->last_flip = now_ms();
	// one that came while just the cursor was under way
	if (plane->next_fb && plane->waiting_fence < 0)
		show_next(plane);
	if (with_frame)
		tell_frame(plane, time);
	if (plane->card->cursor_with_frames)
		primary_plane_cursor_changed(plane);
}
#endif

static void
handle_swc_event(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct primary_plane *plane =
	    wl_container_of(listener, plane, swc_listener);

	switch (event->type) {
	case SWC_EVENT_ACTIVATED:
#ifdef ENABLE_DRM
		mouse_lock();
		plane->need_modeset = true;
		mouse_unlock();
#else
		compositor_damage_all();
#endif
		break;
	}
}

bool
#ifdef ENABLE_DRM
primary_plane_initialize(struct primary_plane *plane, struct drm_card *card, uint32_t crtc,
                         struct mode *mode, uint32_t *connectors,
                         uint32_t num_connectors)
#else
primary_plane_initialize(struct primary_plane *plane, struct mode *mode)
#endif
{
#ifdef ENABLE_DRM
	uint32_t *plane_connectors;

	if (!(plane->original_crtc_state = drmModeGetCrtc(card->fd, crtc))) {
		ERROR("Failed to get CRTC state for CRTC %u: %s\n", crtc,
		      strerror(errno));
		goto error0;
	}

	wl_array_init(&plane->connectors);
	plane_connectors = wl_array_add(&plane->connectors,
	                                num_connectors * sizeof(connectors[0]));

	if (!plane_connectors) {
		ERROR("Failed to allocate connector array\n");
		goto error1;
	}

	memcpy(plane_connectors, connectors,
	       num_connectors * sizeof(connectors[0]));
	plane->card = card;
	plane->crtc = crtc;
	plane->fence = plane->waiting_fence = -1;
	mouse_lock();
	plane->cursor_timer = wl_event_loop_add_timer(mouse_loop(), &handle_cursor_timer, plane);
	mouse_unlock();
	plane->need_modeset = true;
	view_initialize(&plane->view, &view_impl);
	plane->view.geometry.width = mode->width;
	plane->view.geometry.height = mode->height;
	plane->drm_handler.page_flip = &handle_page_flip;
	plane->swc_listener.notify = &handle_swc_event;
	plane->mode = *mode;
#else
	view_initialize(&plane->view, &view_impl);
	plane->view.geometry.width = mode->width;
	plane->view.geometry.height = mode->height;
	plane->mode = *mode;
#endif
	plane->swc_listener.notify = &handle_swc_event;
	wl_signal_add(&swc.event_signal, &plane->swc_listener);

	return true;

#ifdef ENABLE_DRM
error1:
	drmModeFreeCrtc(plane->original_crtc_state);
error0:
	return false;
#endif
}

void
primary_plane_finalize(struct primary_plane *plane)
{
	wl_list_remove(&plane->swc_listener.link);
#ifdef ENABLE_DRM
	mouse_lock();
	stop_waiting(plane);
	if (plane->cursor_timer)
		wl_event_source_remove(plane->cursor_timer);
	plane->cursor_timer = NULL;
	mouse_unlock();
	if (plane->fence >= 0)
		close(plane->fence);
	wl_array_release(&plane->connectors);
	// the last frame, whose card may be let go now
	if (plane->view.buffer)
		wld_buffer_unreference(plane->view.buffer);
	plane->view.buffer = NULL;
	drmModeCrtcPtr crtc = plane->original_crtc_state;
	// with ARGON_KEEP_PICTURE the last picture stays, what was there before us is long gone
	if (!getenv("ARGON_KEEP_PICTURE"))
		drmModeSetCrtc(plane->card->fd, crtc->crtc_id, crtc->buffer_id, crtc->x,
		               crtc->y, NULL, 0, &crtc->mode);
	drmModeFreeCrtc(crtc);
#else
	(void)plane;
#endif
}
