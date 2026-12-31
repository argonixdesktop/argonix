/* swc: dmabuf_gl.c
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

#include "dmabuf.h"
#include "internal.h"
#include "util.h"
#include "wayland_buffer.h"

#include "linux-dmabuf-unstable-v1-server-protocol.h"
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wld/wld.h>

#define MOD_LINEAR 0ull
#define MOD_INVALID 0x00ffffffffffffffull

/* linux-dmabuf for a compositor that draws with GL: a client's buffer is imported as a texture of the compositor's own
 * context and drawn from in place, so a GPU client reaches the screen with no copy through memory */

static void dmabuf_trace(const char *fmt, ...)
{
	va_list ap;

	if (!getenv("NEUWLD_TRACE"))
		return;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

static struct wld_renderer *renderer;

/* what a client may send. The order is the one programs choose in, so what they have used all along stays first. A format that
 * is missing here ends the client: Android draws all its windows with red and blue the other way around */
static const uint32_t formats[] = { WLD_FORMAT_XRGB8888, WLD_FORMAT_ARGB8888, WLD_FORMAT_XBGR8888, WLD_FORMAT_ABGR8888, WLD_FORMAT_RGB565 };

static bool
known_format(uint32_t format)
{
	for (size_t i = 0; i < ARRAY_LENGTH(formats); i++)
		if (formats[i] == format)
			return true;
	return false;
}

struct params {
	struct wl_resource *resource;
	// fd is -1 for one that was not told
	struct wld_dmabuf_plane planes[WLD_DMABUF_MAX_PLANES];
	uint64_t modifier;
	bool created;
};

static void
close_planes(struct params *params)
{
	for (int i = 0; i < WLD_DMABUF_MAX_PLANES; i++) {
		if (params->planes[i].fd >= 0)
			close(params->planes[i].fd);
		params->planes[i].fd = -1;
	}
}

static void
dmabuf_destroy_resource(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void
add(struct wl_client *client, struct wl_resource *resource, int32_t fd, uint32_t i, uint32_t offset, uint32_t stride,
    uint32_t modifier_hi, uint32_t modifier_lo)
{
	struct params *params = wl_resource_get_user_data(resource);

	if (params->created) {
		close(fd);
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED, "buffer already created");
		return;
	}
	if (i >= WLD_DMABUF_MAX_PLANES) {
		close(fd);
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX, "plane index too large");
		return;
	}
	if (params->planes[i].fd >= 0) {
		close(fd);
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_SET, "plane %u is there already", i);
		return;
	}
	params->planes[i] = (struct wld_dmabuf_plane){ .fd = fd, .offset = offset, .pitch = stride };
	// one layout is for the whole picture, every plane says the same
	params->modifier = (uint64_t)modifier_hi << 32 | modifier_lo;
}

static void
create_immed(struct wl_client *client, struct wl_resource *resource, uint32_t id, int32_t width, int32_t height, uint32_t format,
             uint32_t flags)
{
	struct params *params = wl_resource_get_user_data(resource);
	struct wld_buffer *buffer;
	struct wl_resource *buffer_resource;
	int count = 0;

	while (count < WLD_DMABUF_MAX_PLANES && params->planes[count].fd >= 0)
		count++;
	if (1)
		dmabuf_trace("neuswc: dma-buf create %dx%d format %x planes %d fd %d stride %u modifier %llx renderer %p\n", width, height, format,
		        count, params->planes[0].fd, params->planes[0].pitch, (unsigned long long)params->modifier, (void *)renderer);
	if (params->created) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED, "buffer already created");
		return;
	}
	params->created = true;
	if (!known_format(format)) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT, "unsupported format %#x", format);
		return;
	}
	for (int i = count; i < WLD_DMABUF_MAX_PLANES; i++)
		if (count == 0 || params->planes[i].fd >= 0) {
			wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE, "missing plane %d", count);
			return;
		}
	if (width <= 0 || height <= 0) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "bad size");
		return;
	}
	buffer = wld_gl_import_dmabuf(renderer, params->planes, count, width, height, format, params->modifier);
	close_planes(params);
	if (!buffer) {
		zwp_linux_buffer_params_v1_send_failed(resource);
		// create makes no object then, create_immed has named one
		if (id == 0)
			return;
	}
	buffer_resource = wayland_buffer_create_resource(client, 1, id, buffer);
	if (!buffer_resource) {
		if (buffer)
			wld_buffer_unreference(buffer);
		wl_resource_post_no_memory(resource);
		return;
	}
	if (id == 0 && buffer)
		zwp_linux_buffer_params_v1_send_created(resource, buffer_resource);
}

static void
create(struct wl_client *client, struct wl_resource *resource, int32_t width, int32_t height, uint32_t format, uint32_t flags)
{
	create_immed(client, resource, 0, width, height, format, flags);
}

static const struct zwp_linux_buffer_params_v1_interface params_impl = {
    .destroy = dmabuf_destroy_resource,
    .add = add,
    .create = create,
    .create_immed = create_immed,
};

static void
params_destroy(struct wl_resource *resource)
{
	struct params *params = wl_resource_get_user_data(resource);

	close_planes(params);
	free(params);
}

static void
create_params(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct params *params = calloc(1, sizeof(*params));

	if (1)
		dmabuf_trace("neuswc: linux-dmabuf create_params\n");
	if (!params) {
		wl_resource_post_no_memory(resource);
		return;
	}
	for (int i = 0; i < WLD_DMABUF_MAX_PLANES; i++)
		params->planes[i].fd = -1;
	params->resource = wl_resource_create(client, &zwp_linux_buffer_params_v1_interface, wl_resource_get_version(resource), id);
	if (!params->resource) {
		free(params);
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(params->resource, &params_impl, params, params_destroy);
}

/* version 4: the formats go out as a table in a file and the feedback names the compositor's render node (main_device), which
 * is how a client picks the GPU to draw on (Mesa's Wayland EGL and Vulkan WSI read it). A buffer from another GPU, imported
 * and drawn from here, made an RX 7800 XT reject the compositor's submissions (amdgpu EBUSY), so the device has to match */
// the layout the client's driver picked, and linear. Where the drawing GPU names layouts of its own it is those, and linear last:
// a program on another GPU makes no other, and without it that GPU's driver shows no window at all
static uint64_t modifiers[32] = { MOD_INVALID, MOD_LINEAR };
static size_t modifier_count = 2;
#define TABLE_ENTRIES (ARRAY_LENGTH(formats) * modifier_count)

static void
choose_modifiers(void)
{
	bool plain;
	size_t n = wld_gl_own_layouts(renderer, modifiers, ARRAY_LENGTH(modifiers) - 1, &plain);

	// Mesa's drivers name up to dozens. The first two are what programs have been offered here all along, and draw in
	if (plain && n > 2)
		n = 2;
	if (n) {
		modifiers[n] = MOD_LINEAR;
		modifier_count = n + 1;
	}
}

// the drawing GPU named its layouts for four bytes a pixel, with two only the plain one and the driver's own choice are sure
static bool
offered(uint32_t format, uint64_t modifier)
{
	return format != WLD_FORMAT_RGB565 || modifier == MOD_LINEAR || modifier == MOD_INVALID;
}

static struct {
	int fd;
	uint32_t size;
	dev_t device;
	// whether the drawing GPU takes any layout of its own driver, else only linear buffers
	bool any_layout;
	// told again when that changes
	struct wl_list resources;
} feedback = { .fd = -1, .any_layout = true, .resources = { &feedback.resources, &feedback.resources } };

static void
feedback_destroy(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static const struct zwp_linux_dmabuf_feedback_v1_interface feedback_impl = {
	.destroy = feedback_destroy,
};

static void
send_feedback(struct wl_resource *fb)
{
	struct wl_array device, indices;

	wl_array_init(&device);
	wl_array_init(&indices);
	if (wl_array_add(&device, sizeof(dev_t)))
		memcpy(device.data, &feedback.device, sizeof(dev_t));
	for (uint16_t i = 0; i < TABLE_ENTRIES; i++) {
		uint16_t *index;

		if ((!feedback.any_layout && modifiers[i % modifier_count] != MOD_LINEAR) ||
		    !offered(formats[i / modifier_count], modifiers[i % modifier_count]))
			continue;
		if ((index = wl_array_add(&indices, sizeof(*index))))
			*index = i;
	}
	zwp_linux_dmabuf_feedback_v1_send_format_table(fb, feedback.fd, feedback.size);
	zwp_linux_dmabuf_feedback_v1_send_main_device(fb, &device);
	zwp_linux_dmabuf_feedback_v1_send_tranche_target_device(fb, &device);
	zwp_linux_dmabuf_feedback_v1_send_tranche_flags(fb, 0);
	zwp_linux_dmabuf_feedback_v1_send_tranche_formats(fb, &indices);
	zwp_linux_dmabuf_feedback_v1_send_tranche_done(fb);
	zwp_linux_dmabuf_feedback_v1_send_done(fb);
	wl_array_release(&device);
	wl_array_release(&indices);
	dmabuf_trace("neuswc: linux-dmabuf feedback sent, main device %#llx\n", (unsigned long long)feedback.device);
}

static void
create_feedback(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct wl_resource *fb = wl_resource_create(client, &zwp_linux_dmabuf_feedback_v1_interface, wl_resource_get_version(resource), id);

	if (!fb) {
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(fb, &feedback_impl, NULL, &remove_resource);
	wl_list_insert(&feedback.resources, wl_resource_get_link(fb));
	send_feedback(fb);
}

static void
get_default_feedback(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	create_feedback(client, resource, id);
}

// one surface's feedback is the default one: the compositor draws every surface on its one GPU
static void
get_surface_feedback(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface)
{
	create_feedback(client, resource, id);
}

static const struct zwp_linux_dmabuf_v1_interface dmabuf_impl = {
    .destroy = dmabuf_destroy_resource,
    .create_params = create_params,
    .get_default_feedback = get_default_feedback,
    .get_surface_feedback = get_surface_feedback,
};

// the format table, an unlinked file a client maps: 16 bytes an entry, format, padding, modifier
static bool
make_format_table(void)
{
	struct { uint32_t format, pad; uint64_t modifier; } table[ARRAY_LENGTH(formats) * ARRAY_LENGTH(modifiers)];
	const char *dir = getenv("XDG_RUNTIME_DIR");
	char path[256];
	size_t n = 0;
	int fd;

	if (feedback.fd >= 0)
		return true;
	for (size_t i = 0; i < ARRAY_LENGTH(formats); ++i)
		for (size_t m = 0; m < modifier_count; ++m) {
			table[n].format = formats[i];
			table[n].pad = 0;
			table[n++].modifier = modifiers[m];
		}
	snprintf(path, sizeof(path), "%s/neuswc-dmabuf-XXXXXX", dir && *dir ? dir : "/tmp");
	fd = mkstemp(path);
	if (fd < 0)
		return false;
	unlink(path);
	if (write(fd, table, n * sizeof(table[0])) != (ssize_t)(n * sizeof(table[0]))) {
		close(fd);
		return false;
	}
	feedback.fd = fd;
	feedback.size = (uint32_t)(n * sizeof(table[0]));
	return true;
}

static void
bind_dmabuf(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &zwp_linux_dmabuf_v1_interface, version, id);

	if (1)
		dmabuf_trace("neuswc: a client binds linux-dmabuf version %u\n", version);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &dmabuf_impl, NULL, NULL);
	// from version 4 the formats come only from the feedback's table
	if (version >= 4)
		return;
	for (size_t i = 0; i < ARRAY_LENGTH(formats); ++i) {
		if (version >= 3) {
			for (size_t m = 0; m < modifier_count; ++m)
				if (offered(formats[i], modifiers[m]))
					zwp_linux_dmabuf_v1_send_modifier(resource, formats[i], modifiers[m] >> 32, modifiers[m] & 0xffffffff);
		} else
			zwp_linux_dmabuf_v1_send_format(resource, formats[i]);
	}
}

struct wl_global *
swc_dmabuf_create_gl(struct wl_display *display, struct wld_renderer *gl_renderer, const char *render_node)
{
	struct stat st;
	uint32_t version = 3;

	renderer = gl_renderer;
	choose_modifiers();
	// version 4 only with a render node to name, a client then knows which GPU its buffers must come from. ARGON_DMABUF_V3=1 stays on 3
	if (render_node && !getenv("ARGON_DMABUF_V3") && stat(render_node, &st) == 0 && S_ISCHR(st.st_mode) && make_format_table()) {
		feedback.device = st.st_rdev;
		version = 4;
	}
	fprintf(stderr, "neuswc: linux-dmabuf version %u%s%s\n", version, version >= 4 ? ", main device " : "",
	        version >= 4 ? render_node : "");
	return wl_global_create(display, &zwp_linux_dmabuf_v1_interface, version, NULL, &bind_dmabuf);
}

void
swc_dmabuf_use(struct wld_renderer *new_renderer, const char *render_node, bool any_layout)
{
	struct wl_resource *resource;
	struct stat st;
	dev_t device = feedback.device;

	renderer = new_renderer;
	if (render_node && stat(render_node, &st) == 0 && S_ISCHR(st.st_mode))
		device = st.st_rdev;
	if (device == feedback.device && any_layout == feedback.any_layout)
		return;
	feedback.device = device;
	feedback.any_layout = any_layout;
	wl_resource_for_each(resource, &feedback.resources)
		send_feedback(resource);
}
