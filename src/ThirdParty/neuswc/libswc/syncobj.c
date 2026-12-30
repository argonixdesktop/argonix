// syncobj.c - linux-drm-syncobj-v1: programs say when a buffer is drawn and hear when it is free again
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
//
// NVIDIA's driver leaves no fences on the buffers it shares, so without this its frames are shown before they are drawn.
// A commit whose buffer is not drawn yet waits in its surface's queue (surface.c), the desktop goes on without it.

#include "syncobj.h"
#include "backend.h"
#include "drm.h"
#include "internal.h"
#include "surface.h"
#include "util.h"

#include "linux-drm-syncobj-v1-server-protocol.h"
// brings libdrm's own drm.h, whose name ours has too
#include <drm_fourcc.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <wayland-server.h>
#include <wld/wld.h>
#include <xf86drm.h>

struct sync_timeline {
	uint32_t handle;
	// the resource and every point on it
	unsigned uses;
};

struct sync_surface {
	struct surface *surface;
	struct wl_listener surface_destroy;
};

static void
timeline_drop(struct sync_timeline *timeline)
{
	if (--timeline->uses > 0)
		return;
	drmSyncobjDestroy(swc.drm->fd, timeline->handle);
	free(timeline);
}

void
sync_point_clear(struct sync_point *point)
{
	if (point->timeline)
		timeline_drop(point->timeline);
	*point = (struct sync_point){ 0 };
}

void
sync_point_move(struct sync_point *to, struct sync_point *from)
{
	sync_point_clear(to);
	*to = *from;
	*from = (struct sync_point){ 0 };
}

bool
sync_point_reached(const struct sync_point *point)
{
	uint32_t handle;
	uint64_t value = point->value;

	if (!point->timeline)
		return true;
	handle = point->timeline->handle;
	// a point nobody has promised yet is not reached either
	return drmSyncobjTimelineWait(swc.drm->fd, &handle, &value, 1, 0, DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, NULL) == 0;
}

int
sync_point_eventfd(const struct sync_point *point)
{
	int fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);

	if (fd >= 0 && drmSyncobjEventfd(swc.drm->fd, point->timeline->handle, point->value, fd, 0) != 0) {
		close(fd);
		fd = -1;
	}
	return fd;
}

void
sync_point_release(struct sync_point *point, bool drawn)
{
	bool told = false;
	uint32_t handle;
	int fence;

	if (!point->timeline)
		return;
	if (drawn && wld_is_gl(swc.backend->renderer) && (fence = wld_gl_fence(swc.backend->renderer)) >= 0) {
		if (drmSyncobjCreate(swc.drm->fd, 0, &handle) == 0) {
			told = drmSyncobjImportSyncFile(swc.drm->fd, handle, fence) == 0 &&
			       drmSyncobjTransfer(swc.drm->fd, point->timeline->handle, point->value, handle, 0, 0) == 0;
			drmSyncobjDestroy(swc.drm->fd, handle);
		}
		close(fence);
	}
	if (!told && drmSyncobjTimelineSignal(swc.drm->fd, &point->timeline->handle, &point->value, 1) != 0)
		WARNING("Could not tell a program its buffer is free: %s\n", strerror(errno));
	sync_point_clear(point);
}

bool
syncobj_check_commit(struct surface *surface)
{
	const struct sync_point *acquire = &surface->next.acquire, *release = &surface->next.release;
	struct wl_resource *resource = surface->next.sync;
	bool buffer = surface->next.attached && surface->pending.state.buffer_resource;

	if (!resource)
		return true;
	if (!buffer && (acquire->timeline || release->timeline))
		wl_resource_post_error(resource, WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_NO_BUFFER, "points without a buffer");
	else if (buffer && !acquire->timeline)
		wl_resource_post_error(resource, WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_NO_ACQUIRE_POINT, "a buffer without an acquire point");
	else if (buffer && !release->timeline)
		wl_resource_post_error(resource, WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_NO_RELEASE_POINT, "a buffer without a release point");
	else if (buffer && acquire->timeline == release->timeline && acquire->value >= release->value)
		wl_resource_post_error(resource, WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_CONFLICTING_POINTS, "released before it is drawn");
	else
		return true;
	return false;
}

static void
set_point(struct wl_resource *resource, struct wl_resource *timeline_resource, uint32_t high, uint32_t low, bool acquire)
{
	struct sync_surface *sync = wl_resource_get_user_data(resource);
	struct sync_point *point;

	if (!sync->surface) {
		wl_resource_post_error(resource, WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_NO_SURFACE, "the surface is gone");
		return;
	}
	point = acquire ? &sync->surface->next.acquire : &sync->surface->next.release;
	sync_point_clear(point);
	point->timeline = wl_resource_get_user_data(timeline_resource);
	point->timeline->uses++;
	point->value = (uint64_t)high << 32 | low;
}

static void
set_acquire_point(struct wl_client *client, struct wl_resource *resource, struct wl_resource *timeline, uint32_t high, uint32_t low)
{
	set_point(resource, timeline, high, low, true);
}

static void
set_release_point(struct wl_client *client, struct wl_resource *resource, struct wl_resource *timeline, uint32_t high, uint32_t low)
{
	set_point(resource, timeline, high, low, false);
}

static const struct wp_linux_drm_syncobj_surface_v1_interface surface_impl = {
	.destroy = destroy_resource,
	.set_acquire_point = set_acquire_point,
	.set_release_point = set_release_point,
};

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct sync_surface *sync = wl_container_of(listener, sync, surface_destroy);

	sync->surface = NULL;
}

static void
surface_resource_destroyed(struct wl_resource *resource)
{
	struct sync_surface *sync = wl_resource_get_user_data(resource);

	if (sync->surface) {
		sync->surface->next.sync = NULL;
		sync_point_clear(&sync->surface->next.acquire);
		sync_point_clear(&sync->surface->next.release);
		wl_list_remove(&sync->surface_destroy.link);
	}
	free(sync);
}

static void
get_surface(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface_resource)
{
	struct surface *surface = wl_resource_get_user_data(surface_resource);
	struct sync_surface *sync;
	struct wl_resource *made;

	if (surface->next.sync) {
		wl_resource_post_error(resource, WP_LINUX_DRM_SYNCOBJ_MANAGER_V1_ERROR_SURFACE_EXISTS, "the surface has one already");
		return;
	}
	sync = calloc(1, sizeof(*sync));
	made = sync ? wl_resource_create(client, &wp_linux_drm_syncobj_surface_v1_interface, wl_resource_get_version(resource), id) : NULL;
	if (!made) {
		free(sync);
		wl_resource_post_no_memory(resource);
		return;
	}
	sync->surface = surface;
	sync->surface_destroy.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface_resource, &sync->surface_destroy);
	wl_resource_set_implementation(made, &surface_impl, sync, surface_resource_destroyed);
	surface->next.sync = made;
}

static const struct wp_linux_drm_syncobj_timeline_v1_interface timeline_impl = {
	.destroy = destroy_resource,
};

static void
timeline_resource_destroyed(struct wl_resource *resource)
{
	timeline_drop(wl_resource_get_user_data(resource));
}

static void
import_timeline(struct wl_client *client, struct wl_resource *resource, uint32_t id, int32_t fd)
{
	struct sync_timeline *timeline = calloc(1, sizeof(*timeline));
	struct wl_resource *made;
	int failed = timeline ? drmSyncobjFDToHandle(swc.drm->fd, fd, &timeline->handle) : 0;

	close(fd);
	if (!timeline) {
		wl_resource_post_no_memory(resource);
		return;
	}
	if (failed) {
		free(timeline);
		wl_resource_post_error(resource, WP_LINUX_DRM_SYNCOBJ_MANAGER_V1_ERROR_INVALID_TIMELINE, "that is no timeline");
		return;
	}
	timeline->uses = 1;
	made = wl_resource_create(client, &wp_linux_drm_syncobj_timeline_v1_interface, wl_resource_get_version(resource), id);
	if (!made) {
		timeline_drop(timeline);
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(made, &timeline_impl, timeline, timeline_resource_destroyed);
}

static const struct wp_linux_drm_syncobj_manager_v1_interface manager_impl = {
	.destroy = destroy_resource,
	.get_surface = get_surface,
	.import_timeline = import_timeline,
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &wp_linux_drm_syncobj_manager_v1_interface, version, id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

bool
syncobj_create(struct wl_display *display)
{
	uint64_t can = 0;

	if (drmGetCap(swc.drm->fd, DRM_CAP_SYNCOBJ_TIMELINE, &can) != 0 || !can)
		return false;
	// handle 0 is never there: a kernel that knows the call says so
	if (drmSyncobjEventfd(swc.drm->fd, 0, 0, -1, 0) == 0 || errno != ENOENT)
		return false;
	return wl_global_create(display, &wp_linux_drm_syncobj_manager_v1_interface, 1, NULL, bind_manager) != NULL;
}
