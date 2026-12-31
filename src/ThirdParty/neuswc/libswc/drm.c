/* swc: drm.c
 *
 * Copyright (c) 2013-2020 Michael Forney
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

#include "drm.h"
#include "compositor.h"
#include "gpu.h"
#include "dmabuf.h"
#include "event.h"
#include "internal.h"
#include "mouse.h"
#include "launch.h"
#include "output.h"
#include "output_management.h"
#include "displays.h"
#include "plane.h"
#include "screen.h"
#include "syncobj.h"
#include "util.h"
#include "wayland_buffer.h"

#include "wayland-drm-server-protocol.h"
#include <dirent.h>
#include <drm.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <wayland-server.h>
#include <wld/drm.h>
#include <wld/wld.h>
#include <drm_fourcc.h>
#include <libudev.h>
#include <poll.h>
#include <xf86drm.h>

struct swc_drm swc_drm;

static struct {
	char *path;

	struct wl_global *global;
	struct wl_global *dmabuf;
	// the main card was named by hand, and it alone is used
	bool alone;
} drm;

static void
authenticate(struct wl_client *client, struct wl_resource *resource,
             uint32_t magic)
{
	wl_drm_send_authenticated(resource);
}

static void
create_buffer(struct wl_client *client, struct wl_resource *resource,
              uint32_t id, uint32_t name, int32_t width, int32_t height,
              uint32_t stride, uint32_t format)
{
	wl_resource_post_error(
	    resource, WL_DRM_ERROR_INVALID_NAME,
	    "GEM names are not supported, use a PRIME fd instead");
}

static void
create_planar_buffer(struct wl_client *client, struct wl_resource *resource,
                     uint32_t id, uint32_t name, int32_t width, int32_t height,
                     uint32_t format, int32_t offset0, int32_t stride0,
                     int32_t offset1, int32_t stride1, int32_t offset2,
                     int32_t stride2)
{
	wl_resource_post_error(resource, WL_DRM_ERROR_INVALID_FORMAT,
	                       "planar buffers are not supported\n");
}

static void
create_prime_buffer(struct wl_client *client, struct wl_resource *resource,
                    uint32_t id, int32_t fd, int32_t width, int32_t height,
                    uint32_t format, int32_t offset0, int32_t stride0,
                    int32_t offset1, int32_t stride1, int32_t offset2,
                    int32_t stride2)
{
	struct wld_buffer *buffer;
	struct wl_resource *buffer_resource;
	union wld_object object = {.i = fd};

	buffer = wld_import_buffer(swc.drm->context, WLD_DRM_OBJECT_PRIME_FD,
	                           object, width, height, format, stride0);
	close(fd);

	if (!buffer) {
		goto error0;
	}

	buffer_resource = wayland_buffer_create_resource(
	    client, wl_resource_get_version(resource), id, buffer);

	if (!buffer_resource) {
		goto error1;
	}

	return;

error1:
	wld_buffer_unreference(buffer);
error0:
	wl_resource_post_no_memory(resource);
}

static const struct wl_drm_interface drm_impl = {
    .authenticate = authenticate,
    .create_buffer = create_buffer,
    .create_planar_buffer = create_planar_buffer,
    .create_prime_buffer = create_prime_buffer,
};

static int
select_card(const struct dirent *entry)
{
	unsigned num;
	return sscanf(entry->d_name, "card%u", &num) == 1;
}

#ifdef __linux__
// whether a display hangs on this card: 2 the built-in one of a laptop, 1 another, 0 none
static int
card_displays(const char *card)
{
	char pattern[96], status[32];
	glob_t found;
	int best = 0;

	snprintf(pattern, sizeof(pattern), "/sys/class/drm/%.32s-*/status", card);
	if (glob(pattern, 0, NULL, &found) != 0)
		return 0;
	for (size_t i = 0; i < found.gl_pathc; i++) {
		const char *name = found.gl_pathv[i] + strlen("/sys/class/drm/") + strlen(card) + 1;
		FILE *f = fopen(found.gl_pathv[i], "re");
		bool connected = f && fgets(status, sizeof(status), f) && strncmp(status, "connected", 9) == 0;

		if (f)
			fclose(f);
		if (!connected)
			continue;
		bool inside = strncmp(name, "eDP", 3) == 0 || strncmp(name, "LVDS", 4) == 0 || strncmp(name, "DSI", 3) == 0;
		if (best < (inside ? 2 : 1))
			best = inside ? 2 : 1;
	}
	globfree(&found);
	return best;
}

// the card with the display. The one the firmware names decides between equals only: on a laptop whose display was moved to
// its other GPU it can be the wrong one, and then the screen would stay dark. argon_gpu.c chooses the same way
static bool
find_card_with_display(char *path, size_t size)
{
	struct dirent **cards;
	int count = scandir("/dev/dri", &cards, &select_card, &alphasort), best = 0;

	for (int i = 0; i < count; i++) {
		char vga[96];
		int score = card_displays(cards[i]->d_name) * 2, c = 0;

		snprintf(vga, sizeof(vga), "/sys/class/drm/%.32s/device/boot_vga", cards[i]->d_name);
		FILE *f = score ? fopen(vga, "re") : NULL;
		if (f) {
			c = fgetc(f);
			fclose(f);
		}
		score += c == '1';
		if (score > best && snprintf(path, size, "/dev/dri/%s", cards[i]->d_name) < (int)size)
			best = score;
		free(cards[i]);
	}
	if (count >= 0)
		free(cards);
	return best > 0;
}
#endif

static bool
find_primary_drm_device(char *path, size_t size)
{
	struct dirent **cards, *card = NULL;
	int num_cards, ret;
	unsigned index;
	FILE *file;
	unsigned char boot_vga;

	/* SWC_DRM_DEVICE names the card, and a devfs that scandir cannot list still has card0 */
	const char *named = getenv("SWC_DRM_DEVICE");
	if (named && snprintf(path, size, "%s", named) < size) {
		drm.alone = true;
		return true;
	}

#ifdef __linux__
	// a driver may still be starting, or there is no display at all: then it is as before
	for (int i = 0; i < 30; i++) {
		if (find_card_with_display(path, size))
			return true;
		usleep(100000);
	}
#endif

	num_cards = scandir("/dev/dri", &cards, &select_card, &alphasort);

	if (num_cards <= 0) {
		if (access("/dev/dri/card0", R_OK | W_OK) == 0 &&
		    snprintf(path, size, "/dev/dri/card0") < size) {
			return true;
		}
		return false;
	}

	for (index = 0; index < num_cards; ++index) {
		snprintf(path, size, "/sys/class/drm/%s/device/boot_vga",
		         cards[index]->d_name);

		if ((file = fopen(path, "r"))) {
			ret = fscanf(file, "%hhu", &boot_vga);
			fclose(file);

			if (ret == 1 && boot_vga) {
				free(card);
				card = cards[index];
				DEBUG("/dev/dri/%s is the primary GPU\n", card->d_name);
				break;
			}
		}

		if (!card) {
			card = cards[index];
		} else {
			free(cards[index]);
		}
	}

	free(cards);

	if (!card) {
		return false;
	}

	if (snprintf(path, size, "/dev/dri/%s", card->d_name) >= size) {
		return false;
	}

	free(card);
	return true;
}

static bool
find_available_crtc(struct drm_card *card, drmModeRes *resources, drmModeConnector *connector,
                    uint32_t taken_crtcs, int *crtc_index)
{
	int i, j;
	uint32_t possible_crtcs;
	drmModeEncoder *encoder;

	for (i = 0; i < connector->count_encoders; ++i) {
		encoder = drmModeGetEncoder(card->fd, connector->encoders[i]);
		if (!encoder) {
			continue;
		}
		possible_crtcs = encoder->possible_crtcs;
		drmModeFreeEncoder(encoder);

		for (j = 0; j < resources->count_crtcs; ++j) {
			if ((possible_crtcs & (1 << j)) && !(taken_crtcs & (1 << j))) {
				*crtc_index = j;
				return true;
			}
		}
	}

	return false;
}

static void
handle_vblank(int fd, unsigned int sequence, unsigned int sec,
              unsigned int usec, void *data)
{
}

static void
handle_page_flip(int fd, unsigned int sequence, unsigned int sec,
                 unsigned int usec, unsigned int crtc_id, void *data)
{
	struct drm_handler *handler = data;

	handler->page_flip(handler, sec * 1000 + usec / 1000);
}

static drmEventContext event_context = {
    .version = DRM_EVENT_CONTEXT_VERSION,
    .vblank_handler = handle_vblank,
    .page_flip_handler2 = handle_page_flip,
};

static int
handle_data(int fd, uint32_t mask, void *data)
{
	mouse_lock();
	drmHandleEvent(fd, &event_context);
	mouse_unlock();
	return 1;
}

static void
bind_drm(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource;

	resource = wl_resource_create(client, &wl_drm_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &drm_impl, NULL, NULL);

	if (version >= 2) {
		wl_drm_send_capabilities(resource, WL_DRM_CAPABILITY_PRIME);
	}

	wl_drm_send_device(resource, drm.path);
	wl_drm_send_format(resource, WL_DRM_FORMAT_XRGB8888);
	wl_drm_send_format(resource, WL_DRM_FORMAT_ARGB8888);
}

// Most drivers move the cursor at once whatever else is under way. NVIDIA's makes the caller wait until the frame before is
// on the display, up to a whole refresh for each display and each movement, and the desktop stands still meanwhile.
// ARGON_CURSOR_WITH_FRAMES=0 or 1 decides for it, for tests
static bool
moves_cursor_slowly(int fd)
{
	const char *wanted = getenv("ARGON_CURSOR_WITH_FRAMES");
	drmVersionPtr version;
	bool slow;

	if (wanted)
		return atoi(wanted) != 0;
	version = drmGetVersion(fd);
	slow = version && version->name && strcmp(version->name, "nvidia-drm") == 0;
	drmFreeVersion(version);
	return slow;
}

bool
drm_choose_way(struct drm_card *card)
{
	bool fetches = false;

	if (card == swc.drm->main)
		return false;
	if (card->fetches >= 0 && wld_gl_fetches(swc.backend->renderer, card->render_node) &&
	    wld_drm_set_scanout(card->context, WLD_DRM_SCANOUT_FETCHED)) {
		struct wld_buffer *probe = card->fetches ? NULL : wld_create_buffer(card->context, 256, 64, WLD_FORMAT_XRGB8888, WLD_DRM_FLAG_SCANOUT);

		if (!card->fetches) {
			union wld_object by;

			// a driver without such buffers gives a plain one
			card->fetches = probe && wld_export(probe, WLD_DRM_OBJECT_FETCHED_BY, &by) && drm_get_framebuffer(card, probe) != 0 ? 1 : -1;
			MESSAGE("INFO", "%s %s\n", card->path, card->fetches > 0 ? "fetches its frames by itself" : "has no buffers to fetch frames into, the CPU brings them");
		}
		if (probe)
			wld_buffer_unreference(probe);
		fetches = card->fetches > 0;
	}
	if (!fetches)
		wld_drm_set_scanout(card->context, WLD_DRM_SCANOUT_FOREIGN);
	return fetches;
}

bool
drm_still_fetches(struct drm_card *card)
{
	return card->fetches > 0 && wld_gl_fetches(swc.backend->renderer, card->render_node);
}

static void
close_card(struct drm_card *card)
{
	struct plane *plane, *next;

	wl_list_for_each_safe(plane, next, &card->free_planes, link)
		plane_destroy(plane);
	mouse_lock();
	if (card->source)
		wl_event_source_remove(card->source);
	mouse_unlock();
	// the device itself is let go when the last buffer is
	if (card->context)
		wld_destroy_context(card->context);
	if (card->render_node)
		wld_gl_stop_fetching(card->render_node);
	free(card->render_node);
	launch_close_device(card->fd);
	wl_list_remove(&card->link);
	free(card);
}

// the first one is the main one
static struct drm_card *
open_card(const char *path)
{
	bool main = wl_list_empty(&swc.drm->cards);
	struct drm_card *card = calloc(1, sizeof(*card));
	drmModePlaneRes *planes;
	uint64_t val;

	if (!card)
		return NULL;
	snprintf(card->path, sizeof(card->path), "%s", path);
	wl_list_init(&card->free_planes);
	card->fd = launch_open_device(path, O_RDWR | O_CLOEXEC);
	if (card->fd == -1) {
		ERROR("Could not open DRM device at %s\n", path);
		free(card);
		return NULL;
	}
	wl_list_insert(swc.drm->cards.prev, &card->link);
	if (drmSetClientCap(card->fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) < 0) {
		ERROR("Could not enable DRM universal planes\n");
		goto error;
	}
	// frames for another card come late and from a thread, which only the way with the frames waits for without holding up input
	card->cursor_with_frames = (!main || moves_cursor_slowly(card->fd)) && drmSetClientCap(card->fd, DRM_CLIENT_CAP_ATOMIC, 1) == 0;
#ifdef DRM_CLIENT_CAP_CURSOR_PLANE_HOTSPOT
	// a virtual machine's driver hides its cursor planes from atomic clients that do not know of the hot spot
	if (card->cursor_with_frames)
		drmSetClientCap(card->fd, DRM_CLIENT_CAP_CURSOR_PLANE_HOTSPOT, 1);
#endif
	card->cursor_w = drmGetCap(card->fd, DRM_CAP_CURSOR_WIDTH, &val) < 0 ? 64 : val;
	card->cursor_h = drmGetCap(card->fd, DRM_CAP_CURSOR_HEIGHT, &val) < 0 ? 64 : val;
	card->buffers_fd = fcntl(card->fd, F_DUPFD_CLOEXEC, 3);
	if (card->buffers_fd == -1 || !(card->context = wld_drm_create_context(card->buffers_fd))) {
		ERROR("Could not create WLD DRM context\n");
		if (card->buffers_fd != -1)
			close(card->buffers_fd);
		goto error;
	}
	if (!main)
		card->render_node = drmGetRenderDeviceNameFromFd(card->fd);
	if (!main && !wld_drm_set_scanout(card->context, WLD_DRM_SCANOUT_FOREIGN)) {
		ERROR("%s cannot show what another card draws\n", path);
		goto error;
	}
	mouse_lock();
	card->source = wl_event_loop_add_fd(card->cursor_with_frames ? mouse_loop() : swc.event_loop, card->fd, WL_EVENT_READABLE, &handle_data, NULL);
	mouse_unlock();
	if (!card->source) {
		ERROR("Could not create DRM event source\n");
		goto error;
	}
	if (!(planes = drmModeGetPlaneResources(card->fd))) {
		ERROR("Could not get DRM plane resources\n");
		goto error;
	}
	for (uint32_t i = 0; i < planes->count_planes; i++) {
		struct plane *plane = plane_new(card, planes->planes[i]);

		if (plane)
			wl_list_insert(&card->free_planes, &plane->link);
	}
	drmModeFreePlaneResources(planes);
	return card;

error:
	close_card(card);
	return NULL;
}

bool
drm_initialize(void)
{
	char primary[PATH_MAX];
	struct wld_renderer *gpu = NULL;

	wl_list_init(&swc.drm->cards);
	if (!find_primary_drm_device(primary, sizeof(primary))) {
		ERROR("Could not find DRM device\n");
		goto error0;
	}
	if (!(swc.drm->main = open_card(primary)))
		goto error0;
	swc.drm->fd = swc.drm->main->fd;
	swc.drm->context = swc.drm->main->context;
	swc.backend = &swc.drm->backend;
	swc.backend->cursor_width = swc.drm->main->cursor_w;
	swc.backend->cursor_height = swc.drm->main->cursor_h;

	drm.path = drmGetRenderDeviceNameFromFd(swc.drm->fd);
	if (!drm.path) {
		ERROR("Could not determine render node path\n");
		goto error1;
	}

#ifdef ENABLE_GPU
	swc.drm->renderer = gpu = gpu_initialize(swc.drm->context, drm.path);
#endif
	if (!gpu && !(swc.drm->renderer = wld_create_renderer(swc.drm->context))) {
		ERROR("Could not create WLD DRM renderer\n");
		goto error1;
	}
	swc.backend->context = swc.drm->context;
	swc.backend->renderer = swc.drm->renderer;

#ifdef ENABLE_GPU
	// programs draw on the same GPU and hand their buffers over without a copy
	if (wld_is_gl(gpu) || gpu_may_draw()) {
		drm.dmabuf = swc_dmabuf_create_gl(swc.display, gpu, drm.path);
		gpu_start();
		// optional, NVIDIA's driver shows frames early without it
		if (!syncobj_create(swc.display))
			WARNING("No explicit sync, the kernel or the display's driver has none\n");
	} else
#endif
	if (!wld_drm_is_dumb(swc.drm->context)) {
		drm.global = wl_global_create(swc.display, &wl_drm_interface, 2, NULL,
		                              &bind_drm);
		if (!drm.global) {
			ERROR("Could not create wl_drm global\n");
			goto error2;
		}

		drm.dmabuf = swc_dmabuf_create(swc.display);
		if (!drm.dmabuf) {
			WARNING("Could not create wp_linux_dmabuf global\n");
		}
	}

	return true;

error2:
	wld_destroy_renderer(swc.drm->renderer);
error1:
	close_card(swc.drm->main);
error0:
	return false;
}

void
drm_finalize(void)
{
	if (drm.global) {
		wl_global_destroy(drm.global);
	}
#ifdef ENABLE_GPU
	gpu_finalize();
#endif
	// another may draw by now
	wld_destroy_renderer(swc.backend->renderer);
	free(drm.path);
	struct drm_card *card, *next;
	wl_list_for_each_safe(card, next, &swc.drm->cards, link)
		close_card(card);
}

static struct udev_monitor *monitor;
static struct wl_event_source *monitor_source, *monitor_timer;

static struct output *
connector_output(struct drm_card *card, uint32_t connector)
{
	struct screen *screen;
	struct output *output;

	wl_list_for_each(screen, &swc.screens, link)
		wl_list_for_each(output, &screen->outputs, link)
			if (screen->card == card && output->connector == connector)
				return output;
	return NULL;
}

struct wl_list drm_displays_off = { &drm_displays_off, &drm_displays_off };

bool
drm_name_taken(const char *name, const struct drm_card *card, uint32_t connector)
{
	struct screen *screen;
	struct output *output;

	wl_list_for_each(screen, &swc.screens, link)
		wl_list_for_each(output, &screen->outputs, link)
			if (strcmp(output->name, name) == 0 && (output->card != card || output->connector != connector))
				return true;
	wl_list_for_each(output, &drm_displays_off, off_link)
		if (strcmp(output->name, name) == 0 && (output->card != card || output->connector != connector))
			return true;
	return false;
}

static void
forget_off(struct output *output)
{
	wl_list_remove(&output->off_link);
	output_management_output_removed(output);
	output_destroy(output);
}

static struct screen *
connect_screen(struct drm_card *card, drmModeConnector *connector)
{
	struct plane *plane, *cursor_plane = NULL;
	struct output *output;
	struct screen *screen = NULL;
	uint32_t taken_crtcs = 0, taken_ids = 0, id;
	drmModeRes *resources;
	int crtc_index;

	wl_list_for_each(screen, &swc.screens, link) {
		taken_ids |= 1u << screen->id;
		if (screen->card == card)
			taken_crtcs |= 1u << screen->crtc_index;
	}
	screen = NULL;
	if (!(resources = drmModeGetResources(card->fd)))
		return NULL;
	if (!find_available_crtc(card, resources, connector, taken_crtcs, &crtc_index) || taken_ids == UINT32_MAX) {
		WARNING("Could not find CRTC for connector %u\n", connector->connector_id);
		goto done;
	}
	// its bit in every mask of screens. Two cards count their CRTCs alike
	id = crtc_index;
	if (taken_ids & 1u << id)
		for (id = 0; taken_ids & 1u << id; id++);
	wl_list_for_each(plane, &card->free_planes, link)
	{
		if (plane->type == DRM_PLANE_TYPE_CURSOR && plane->possible_crtcs & 1 << crtc_index) {
			wl_list_remove(&plane->link);
			wl_list_init(&plane->link);
			cursor_plane = plane;
			break;
		}
	}
	// with frames the cursor goes out in their commits, which only planes can
	if (!cursor_plane && !card->cursor_with_frames)
		cursor_plane = plane_new_legacy(card, resources->crtcs[crtc_index], crtc_index);
	if (!cursor_plane)
		WARNING("Could not find cursor plane for CRTC %d\n", crtc_index);
	if (!(output = output_new(card, connector, true)))
		goto error;
	if (!(screen = screen_new(card, resources->crtcs[crtc_index], output, cursor_plane))) {
		output_destroy(output);
		goto error;
	}
	output->screen = screen;
	screen->id = id;
	screen->crtc_index = crtc_index;
	if (card != swc.drm->main)
		MESSAGE("INFO", "display %s is on %s, frames are brought there\n", output->name, card->path);
	// in the order they came: the first is at 0,0 and the main one, which others take from the list's head
	wl_list_insert(swc.screens.prev, &screen->link);
	goto done;

error:
	if (cursor_plane)
		wl_list_insert(&card->free_planes, &cursor_plane->link);
done:
	drmModeFreeResources(resources);
	return screen;
}

// the other cards with a display. One without is left alone, on a laptop it sleeps
static void
open_cards(void)
{
	struct dirent **names;
	int count = drm.alone ? 0 : scandir("/dev/dri", &names, &select_card, &alphasort);

	for (int i = 0; i < count; i++) {
		struct drm_card *card;
		char path[64];
		bool open = false;

		snprintf(path, sizeof(path), "/dev/dri/%.32s", names[i]->d_name);
		wl_list_for_each(card, &swc.drm->cards, link)
			open |= strcmp(card->path, path) == 0;
		if (!open && card_displays(names[i]->d_name))
			open_card(path);
		free(names[i]);
	}
	if (count > 0)
		free(names);
}

static void
close_unused_cards(void)
{
	struct drm_card *card, *next;
	struct screen *screen;
	struct output *off;

	wl_list_for_each_safe(card, next, &swc.drm->cards, link)
	{
		bool used = card == swc.drm->main || card_displays(card->path + strlen("/dev/dri/"));

		wl_list_for_each(screen, &swc.screens, link)
			used |= screen->card == card;
		wl_list_for_each(off, &drm_displays_off, off_link)
			used |= off->card == card;
		if (!used) {
			MESSAGE("INFO", "no display on %s any more\n", card->path);
			close_card(card);
		}
	}
}

bool
drm_create_screens(struct wl_list *screens)
{
	struct drm_card *card;

	(void)screens;
	open_cards();
	wl_list_for_each(card, &swc.drm->cards, link)
	{
		drmModeRes *resources = drmModeGetResources(card->fd);

		if (!resources) {
			ERROR("Could not get DRM resources\n");
			if (card == swc.drm->main)
				return false;
			continue;
		}
		for (int i = 0; i < resources->count_connectors; ++i) {
			drmModeConnector *connector = drmModeGetConnector(card->fd, resources->connectors[i]);

			if (connector && connector->connection == DRM_MODE_CONNECTED && connector->count_modes > 0)
				connect_screen(card, connector);
			drmModeFreeConnector(connector);
		}
		drmModeFreeResources(resources);
	}

	return true;
}

// handles one round of the devices' events, false when none came in time
bool
drm_wait(int milliseconds)
{
	struct pollfd p[16];
	struct drm_card *card;
	nfds_t count = 0;

	p[count++] = (struct pollfd){ .fd = mouse_told_fd(), .events = POLLIN };
	// the mouse thread has the others
	wl_list_for_each(card, &swc.drm->cards, link)
		if (count < ARRAY_LENGTH(p) && !card->cursor_with_frames)
			p[count++] = (struct pollfd){ .fd = card->fd, .events = POLLIN };
	if (poll(p, count, milliseconds) <= 0)
		return false;
	for (nfds_t i = 1; i < count; i++)
		if (p[i].revents)
			handle_data(p[i].fd, WL_EVENT_READABLE, NULL);
	mouse_handle_told();
	return true;
}

void
drm_keep_picture(void)
{
	struct screen *screen;

	if (!getenv("ARGON_KEEP_PICTURE"))
		return;
	wl_list_for_each(screen, &swc.screens, link) {
		drmModeCrtc *crtc = drmModeGetCrtc(screen->card->fd, screen->crtc);

		// no longer ours to remove, so nothing below can take it off the display
		if (crtc && crtc->buffer_id && drmModeCloseFB(screen->card->fd, crtc->buffer_id) != 0)
			WARNING("The last picture does not stay: %s\n", strerror(errno));
		drmModeFreeCrtc(crtc);
	}
}

void
drm_release_screen(struct screen *screen)
{
	struct plane *cursor = screen->planes.cursor;

	mouse_lock();
	if (cursor) {
		plane_hide(cursor, screen->crtc);
		cursor->shown = cursor->dirty = false;
		wl_list_remove(&cursor->mouse_link);
		wl_list_init(&cursor->mouse_link);
		cursor->screen = NULL;
		screen->planes.cursor = NULL;
		wl_list_insert(&screen->card->free_planes, &cursor->link);
	}
	drmModeSetCrtc(screen->card->fd, screen->crtc, 0, 0, 0, NULL, 0, NULL);
	mouse_unlock();
}

bool
drm_switch_off(struct screen *screen)
{
	struct output *was = wl_container_of(screen->outputs.next, was, link), *output = NULL;
	drmModeConnector *connector;

	if (swc.screens.next->next == &swc.screens || !(connector = drmModeGetConnector(screen->card->fd, was->connector)))
		return false;
	output = output_new(screen->card, connector, false);
	drmModeFreeConnector(connector);
	if (!output)
		return false;
	wl_list_insert(&drm_displays_off, &output->off_link);
	screen_remove(screen);
	output_management_output_added(output);
	output_management_changed();
	return true;
}

struct screen *
drm_switch_on(struct output *output)
{
	drmModeConnector *connector = drmModeGetConnector(output->card->fd, output->connector);
	struct screen *screen = NULL;

	if (connector && connector->connection == DRM_MODE_CONNECTED && (screen = connect_screen(output->card, connector))) {
		forget_off(output);
		screen_added(screen);
	}
	drmModeFreeConnector(connector);
	return screen;
}

// a different display can be on the same socket by now
static bool
same_display(struct output *output, drmModeConnector *connector)
{
	struct mode *mode = output->modes.data;

	if (output->modes.size / sizeof(*mode) != (size_t)connector->count_modes)
		return false;
	for (int i = 0; i < connector->count_modes; i++)
		if (mode[i].width != connector->modes[i].hdisplay || mode[i].height != connector->modes[i].vdisplay)
			return false;
	return true;
}

// a display switched off and on again, or whose cable the driver gave up on. Setting the mode without need can blink
static bool
lost_picture(struct screen *screen, drmModeConnector *connector)
{
	drmModeCrtc *crtc = drmModeGetCrtc(screen->card->fd, screen->crtc);
	bool lost = !crtc || !crtc->mode_valid;

	drmModeFreeCrtc(crtc);
	for (int i = 0; i < connector->count_props && !lost; i++) {
		drmModePropertyRes *property = drmModeGetProperty(screen->card->fd, connector->props[i]);

		if (property && strcmp(property->name, "link-status") == 0)
			lost = connector->prop_values[i] == DRM_MODE_LINK_STATUS_BAD;
		drmModeFreeProperty(property);
	}
	return lost;
}

// displays that came get a screen, the ones that went lose theirs. The last one keeps it, programs need somewhere to be
static void
update_screens(void)
{
	struct drm_card *card;
	struct screen *screen, *next;
	struct { struct drm_card *card; drmModeConnector *connector; bool wanted; } found[32];
	struct output *off, *next_off;
	bool changed = false;
	int count = 0, i;

	if (!swc.active)
		return;
	open_cards();
	wl_list_for_each(card, &swc.drm->cards, link)
	{
		drmModeRes *resources = drmModeGetResources(card->fd);

		// a card can go with its displays, but not the main one
		if (!resources && card == swc.drm->main)
			return;
		for (i = 0; resources && i < resources->count_connectors && count < 32; i++) {
			drmModeConnector *connector = drmModeGetConnector(card->fd, resources->connectors[i]);

			if (connector && connector->connection == DRM_MODE_CONNECTED && connector->count_modes > 0) {
				found[count].card = card;
				found[count].connector = connector;
				found[count++].wanted = true;
			} else if (connector) {
				drmModeFreeConnector(connector);
			}
		}
		drmModeFreeResources(resources);
	}
	if (count == 0) {
		wl_list_for_each(screen, &swc.screens, link)
			screen->gone = true;
		goto done;
	}

	wl_list_for_each(screen, &swc.screens, link)
	{
		struct output *output = wl_container_of(screen->outputs.next, output, link);

		bool was_gone = screen->gone;

		screen->gone = true;
		for (i = 0; i < count; i++) {
			if (found[i].card != screen->card || found[i].connector->connector_id != output->connector || !same_display(output, found[i].connector))
				continue;
			screen->gone = found[i].wanted = false;
			if (was_gone || lost_picture(screen, found[i].connector)) {
				mouse_lock();
				screen->planes.primary.need_modeset = true;
				mouse_unlock();
			}
		}
	}
	// one that is switched off stays so while it is plugged in
	wl_list_for_each_safe(off, next_off, &drm_displays_off, off_link)
	{
		bool there = false;

		for (i = 0; i < count; i++) {
			if (found[i].card != off->card || found[i].connector->connector_id != off->connector || !same_display(off, found[i].connector))
				continue;
			found[i].wanted = false;
			there = true;
		}
		if (!there) {
			forget_off(off);
			changed = true;
		}
	}
	// the new ones first, so there is always one. A socket's former display goes before its new one
	for (int late = 0; late < 2; late++) {
		for (i = 0; i < count; i++) {
			if (!found[i].wanted || (!late && connector_output(found[i].card, found[i].connector->connector_id)))
				continue;
			if ((screen = connect_screen(found[i].card, found[i].connector))) {
				MESSAGE("INFO", "display %s connected\n", ((struct output *)wl_container_of(screen->outputs.next, (struct output *)NULL, link))->name);
				found[i].wanted = false;
				screen_added(screen);
				changed = true;
			}
		}
		if (!late)
			wl_list_for_each_safe(screen, next, &swc.screens, link)
				if (screen->gone && swc.screens.next->next != &swc.screens) {
					MESSAGE("INFO", "display %s disconnected\n", ((struct output *)wl_container_of(screen->outputs.next, (struct output *)NULL, link))->name);
					screen_remove(screen);
					changed = true;
				}
	}
	// the only one there was went as another took its socket
	wl_list_for_each_safe(screen, next, &swc.screens, link)
		if (screen->gone && swc.screens.next->next != &swc.screens)
			screen_remove(screen);
	compositor_damage_all();
	if (changed)
		displays_restore();
done:
	for (i = 0; i < count; i++)
		drmModeFreeConnector(found[i].connector);
	close_unused_cards();
}

static int
handle_monitor_timer(void *data)
{
	(void)data;
	update_screens();
	return 0;
}

// one plug makes several events
static int
handle_monitor(int fd, uint32_t mask, void *data)
{
	struct udev_device *device;
	bool any = false;

	(void)fd, (void)mask, (void)data;
	while ((device = udev_monitor_receive_device(monitor))) {
		any = true;
		udev_device_unref(device);
	}
	if (any)
		wl_event_source_timer_update(monitor_timer, 150);
	return 0;
}

static void
handle_activated(struct wl_listener *listener, void *data)
{
	struct event *event = data;

	(void)listener;
	// another console was in front, or the computer slept
	if (event->type == SWC_EVENT_ACTIVATED && monitor_timer)
		wl_event_source_timer_update(monitor_timer, 150);
}

static struct wl_listener activated_listener = { .notify = handle_activated };

void
drm_watch_displays(void)
{
	struct udev *udev = udev_new();

	if (udev && (monitor = udev_monitor_new_from_netlink(udev, "udev"))) {
		fcntl(udev_monitor_get_fd(monitor), F_SETFL, O_NONBLOCK);
		udev_monitor_filter_add_match_subsystem_devtype(monitor, "drm", NULL);
		if (udev_monitor_enable_receiving(monitor) >= 0) {
			monitor_timer = wl_event_loop_add_timer(swc.event_loop, &handle_monitor_timer, NULL);
			monitor_source = wl_event_loop_add_fd(swc.event_loop, udev_monitor_get_fd(monitor), WL_EVENT_READABLE, &handle_monitor, NULL);
			wl_signal_add(&swc.event_signal, &activated_listener);
		}
	}
	if (!monitor_source)
		WARNING("Displays plugged in later will not be noticed\n");
	if (udev)
		udev_unref(udev);
}

enum { WLD_USER_OBJECT_FRAMEBUFFER = WLD_USER_ID };

struct framebuffer {
	struct wld_exporter exporter;
	struct wld_destructor destructor;
	uint32_t id;
	// stays open as long as the buffer is there
	int fd;
};

static bool
framebuffer_export(struct wld_exporter *exporter, struct wld_buffer *buffer,
                   uint32_t type, union wld_object *object)
{
	struct framebuffer *framebuffer =
	    wl_container_of(exporter, framebuffer, exporter);

	switch (type) {
	case WLD_USER_OBJECT_FRAMEBUFFER:
		object->u32 = framebuffer->id;
		break;
	default:
		return false;
	}

	return true;
}

static void
framebuffer_destroy(struct wld_destructor *destructor)
{
	struct framebuffer *framebuffer =
	    wl_container_of(destructor, framebuffer, destructor);

	drmModeRmFB(framebuffer->fd, framebuffer->id);
	free(framebuffer);
}

uint32_t
drm_get_framebuffer(struct drm_card *card, struct wld_buffer *buffer)
{
	struct framebuffer *framebuffer;
	union wld_object object;
	int ret;

	if (!buffer) {
		return 0;
	}

	if (wld_export(buffer, WLD_USER_OBJECT_FRAMEBUFFER, &object)) {
		return object.u32;
	}

	if (!wld_export(buffer, WLD_DRM_OBJECT_HANDLE, &object)) {
		ERROR("Could not get buffer handle\n");
		return 0;
	}

	if (!(framebuffer = calloc(1, sizeof(*framebuffer)))) {
		return 0;
	}

	framebuffer->fd = card->buffers_fd;
	uint64_t cap = 0;
	union wld_object layout;

	ret = -1;
	if (wld_export(buffer, WLD_DRM_OBJECT_MODIFIER, &layout) && *(uint64_t *)layout.ptr != DRM_FORMAT_MOD_INVALID &&
	    drmGetCap(card->fd, DRM_CAP_ADDFB2_MODIFIERS, &cap) == 0 && cap)
		ret = drmModeAddFB2WithModifiers(card->fd, buffer->width, buffer->height, buffer->format,
		                                 (uint32_t[4]){object.u32}, (uint32_t[4]){buffer->pitch}, (uint32_t[4]){0},
		                                 (uint64_t[4]){*(uint64_t *)layout.ptr}, &framebuffer->id, DRM_MODE_FB_MODIFIERS);
	if (ret < 0)
		ret = drmModeAddFB2(card->fd, buffer->width, buffer->height,
	                    buffer->format, (uint32_t[4]){object.u32},
	                    (uint32_t[4]){buffer->pitch}, (uint32_t[4]){0},
	                    &framebuffer->id, 0);
	if (ret < 0) {
		ERROR("The display does not take a %ux%u buffer: %s\n", buffer->width, buffer->height, strerror(errno));
		free(framebuffer);
		return 0;
	}

	framebuffer->exporter.export = &framebuffer_export;
	wld_buffer_add_exporter(buffer, &framebuffer->exporter);
	framebuffer->destructor.destroy = &framebuffer_destroy;
	wld_buffer_add_destructor(buffer, &framebuffer->destructor);

	return framebuffer->id;
}
