/* swc: libswc/seat.c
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

#include "seat.h"
#include "compositor.h"
#include "data_device.h"
#include "idle.h"
#include "primary_selection.h"
#include "event.h"
#include "internal.h"
#include "keyboard.h"
#include "launch.h"
#ifdef ENABLE_DRM
#include "mouse.h"
#else
#define mouse_lock() ((void)0)
#define mouse_unlock() ((void)0)
#endif
#include "tablet.h"
#include "touch.h"
#include "pointer.h"
#include "screen.h"
#include "surface.h"
#include "util.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <libinput.h>
#if defined(__linux__)
#include <linux/input.h>
#elif defined(__FreeBSD__)
#include <dev/evdev/input.h> /* mirrors linux/input.h functionality */
#endif
#ifdef ENABLE_LIBUDEV
#include <libudev.h>
#endif

#ifndef NETLINK_MASK
#define NETLINK_MASK 4
#endif

struct seat {
	struct swc_seat base;

	char *name;
	uint32_t capabilities;

	struct libinput *libinput;
	// input is read on the mouse thread and handled here, in the order it came. Both with the mouse thread's lock held
	struct wl_event_source *libinput_source, *input_source;
	int input_fd;
	struct wl_array input;

#ifdef ENABLE_LIBUDEV
	struct udev *udev;
#endif

	struct wl_listener swc_listener;

	struct wl_listener keyboard_focus_listener;
	struct pointer pointer;
	struct wl_listener data_device_listener;

	struct wl_global *global;
	struct wl_list resources;
};

static void
handle_keyboard_focus_event(struct wl_listener *listener, void *data)
{
	struct seat *seat =
	    wl_container_of(listener, seat, keyboard_focus_listener);
	struct event *ev = data;
	struct input_focus_event_data *event_data = ev->data;

	if (ev->type != INPUT_FOCUS_EVENT_CHANGED) {
		return;
	}

	if (event_data->new) {
		struct wl_client *client =
		    wl_resource_get_client(event_data->new->surface->resource);

		/* Offer the selection to the new focus. */
		data_device_offer_selection(seat->base.data_device, client);
		primary_selection_offer(client);
	}
}

static void
handle_data_device_event(struct wl_listener *listener, void *data)
{
	struct seat *seat = wl_container_of(listener, seat, data_device_listener);
	struct event *ev = data;

	if (ev->type != DATA_DEVICE_EVENT_SELECTION_CHANGED) {
		return;
	}

	if (seat->base.keyboard->focus.client) {
		data_device_offer_selection(seat->base.data_device,
		                            seat->base.keyboard->focus.client);
	}
}

static void
handle_swc_event(struct wl_listener *listener, void *data)
{
	struct seat *seat = wl_container_of(listener, seat, swc_listener);
	struct event *ev = data;

	switch (ev->type) {
	case SWC_EVENT_DEACTIVATED:
		touch_handle_cancel();
		mouse_lock();
		libinput_suspend(seat->libinput);
		mouse_unlock();
		keyboard_reset(seat->base.keyboard);
		break;
	case SWC_EVENT_ACTIVATED:
		mouse_lock();
		if (libinput_resume(seat->libinput) != 0) {
			WARNING("Failed to resume libinput context\n");
		}
		mouse_unlock();
		break;
	}
}

/* Wayland Seat Interface */
static void
get_pointer(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct seat *seat = wl_resource_get_user_data(resource);

	if (!pointer_bind(&seat->pointer, client, wl_resource_get_version(resource),
	                  id)) {
		wl_resource_post_no_memory(resource);
	}
}

static void
get_keyboard(struct wl_client *client, struct wl_resource *resource,
             uint32_t id)
{
	struct seat *seat = wl_resource_get_user_data(resource);

	if (!keyboard_bind(seat->base.keyboard, client,
	                   wl_resource_get_version(resource), id)) {
		wl_resource_post_no_memory(resource);
	}
}

static void
get_touch(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	(void)resource;
	touch_bind(client, wl_resource_get_version(resource), id);
}

static const struct wl_seat_interface seat_impl = {
	.get_pointer = get_pointer,
	.get_keyboard = get_keyboard,
	.get_touch = get_touch,
	.release = destroy_resource,
};

static void
bind_seat(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct seat *seat = data;
	struct wl_resource *resource;

	resource = wl_resource_create(client, &wl_seat_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &seat_impl, seat,
	                               &remove_resource);
	wl_list_insert(&seat->resources, wl_resource_get_link(resource));

	if (version >= 2) {
		wl_seat_send_name(resource, seat->name);
	}

	wl_seat_send_capabilities(resource, seat->capabilities);
}

static void
update_capabilities(struct seat *seat, uint32_t capabilities)
{
	struct wl_resource *resource;

	if (!(~seat->capabilities & capabilities)) {
		return;
	}

	seat->capabilities |= capabilities;
	wl_list_for_each(resource, &seat->resources, link)
	    wl_seat_send_capabilities(resource, seat->capabilities);
}

static int
open_restricted(const char *path, int flags, void *user_data)
{
	return launch_open_device(path, flags);
}

static void
close_restricted(int fd, void *user_data)
{
	launch_close_device(fd);
}

const struct libinput_interface libinput_interface = {
    .open_restricted = open_restricted,
    .close_restricted = close_restricted,
};

#ifdef __linux__
#include "../../../../linux/input/InputConf.h"
#include <fcntl.h>
#include <notify.h>

#define MAX_POINTERS 32
// the touchpads that are there
static struct libinput_device *pads[MAX_POINTERS];

static bool
is_touchpad(struct libinput_device *device)
{
	return libinput_device_has_capability(device, LIBINPUT_DEVICE_CAP_POINTER) &&
	       libinput_device_config_tap_get_finger_count(device) > 0;
}

static void
configure_touchpads(void)
{
	InputConf conf = input_conf_read();
	uint32_t mode = conf.touchpad == TOUCHPAD_OFF ? LIBINPUT_CONFIG_SEND_EVENTS_DISABLED :
	                conf.touchpad == TOUCHPAD_NO_MOUSE ? LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE :
	                LIBINPUT_CONFIG_SEND_EVENTS_ENABLED;

	for (int i = 0; i < MAX_POINTERS; i++) {
		struct libinput_device *d = pads[i];

		if (!d)
			continue;
		// not every touchpad knows the mode that depends on a mouse
		if (libinput_device_config_send_events_set_mode(d, mode) != LIBINPUT_CONFIG_STATUS_SUCCESS)
			libinput_device_config_send_events_set_mode(d, LIBINPUT_CONFIG_SEND_EVENTS_ENABLED);
		libinput_device_config_tap_set_enabled(d, conf.tap ? LIBINPUT_CONFIG_TAP_ENABLED : LIBINPUT_CONFIG_TAP_DISABLED);
		if (libinput_device_config_scroll_has_natural_scroll(d))
			libinput_device_config_scroll_set_natural_scroll_enabled(d, conf.natural);
		if (libinput_device_config_dwt_is_available(d))
			libinput_device_config_dwt_set_enabled(d, conf.typing ? LIBINPUT_CONFIG_DWT_ENABLED : LIBINPUT_CONFIG_DWT_DISABLED);
	}
}

static void
track_pointer(struct libinput_device *device, bool added)
{
	if (!is_touchpad(device))
		return;
	for (int i = 0; i < MAX_POINTERS; i++) {
		if (pads[i] != (added ? NULL : device))
			continue;
		pads[i] = added ? libinput_device_ref(device) : NULL;
		if (!added)
			libinput_device_unref(device);
		break;
	}
	if (added)
		configure_touchpads();
}

static int
handle_input_conf(int fd, uint32_t mask, void *data)
{
	int token;

	(void)mask, (void)data;
	while (read(fd, &token, sizeof(token)) == sizeof(token))
		;
	mouse_lock();
	configure_touchpads();
	mouse_unlock();
	pointer_set_speed(input_conf_read().speed);
	return 0;
}

static void
watch_input_conf(void)
{
	int fd, token;

	if (notify_register_file_descriptor(INPUT_CHANGED, &fd, 0, &token) != NOTIFY_STATUS_OK)
		return;
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE, &handle_input_conf, NULL);
}
#endif

static uint32_t
device_capabilities(struct libinput_device *device)
{
	uint32_t capabilities = 0;

	if (libinput_device_has_capability(device, LIBINPUT_DEVICE_CAP_KEYBOARD)) {
		capabilities |= WL_SEAT_CAPABILITY_KEYBOARD;
	}
	if (libinput_device_has_capability(device, LIBINPUT_DEVICE_CAP_POINTER)) {
		capabilities |= WL_SEAT_CAPABILITY_POINTER;
	}
	// a finger is also the pointer for programs that know no touch
	if (libinput_device_has_capability(device, LIBINPUT_DEVICE_CAP_TOUCH)) {
		capabilities |= WL_SEAT_CAPABILITY_TOUCH | WL_SEAT_CAPABILITY_POINTER;
	}

	return capabilities;
}

// an event as libinput told it, whose own ones may only be touched with the lock held
struct input {
	enum libinput_event_type type;
	uint32_t time, key, state;
	// a movement after and before acceleration, or a place on the display from 0 to 1
	wl_fixed_t x, y, raw_x, raw_y;
	double at_x, at_y;
	int32_t slot;
	enum wl_pointer_axis_source source;
	struct { bool there; wl_fixed_t value; int value120; } axes[2];
	struct libinput_device *device;
};

static void
read_axis(struct libinput_event_pointer *p, struct input *in, enum libinput_pointer_axis axis, int i)
{
	if (!libinput_event_pointer_has_axis(p, axis))
		return;
	in->axes[i].there = true;
	in->axes[i].value = wl_fixed_from_double(libinput_event_pointer_get_scroll_value(p, axis));
	if (in->source == WL_POINTER_AXIS_SOURCE_WHEEL)
		in->axes[i].value120 = libinput_event_pointer_get_scroll_value_v120(p, axis);
}

// false for what nobody here wants to know
static bool
read_event(struct seat *seat, struct libinput_event *event, struct input *in)
{
	struct libinput_event_pointer *p;
	struct libinput_event_keyboard *k;
	struct libinput_event_touch *t;
	struct libinput_event_switch *s;

	*in = (struct input){ .type = libinput_event_get_type(event) };
	switch (in->type) {
	case LIBINPUT_EVENT_DEVICE_ADDED:
	case LIBINPUT_EVENT_DEVICE_REMOVED:
		in->device = libinput_device_ref(libinput_event_get_device(event));
		return true;
	case LIBINPUT_EVENT_KEYBOARD_KEY:
		k = libinput_event_get_keyboard_event(event);
		in->time = libinput_event_keyboard_get_time(k);
		in->key = libinput_event_keyboard_get_key(k);
		in->state = libinput_event_keyboard_get_key_state(k);
		return true;
	case LIBINPUT_EVENT_POINTER_MOTION:
		p = libinput_event_get_pointer_event(event);
		in->time = libinput_event_pointer_get_time(p);
		in->raw_x = wl_fixed_from_double(libinput_event_pointer_get_dx(p));
		in->raw_y = wl_fixed_from_double(libinput_event_pointer_get_dy(p));
		pointer_accelerate(&seat->pointer, in->time, in->raw_x, in->raw_y, &in->x, &in->y);
#ifdef ENABLE_DRM
		mouse_moved(in->x, in->y);
#endif
		return true;
	case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE:
		p = libinput_event_get_pointer_event(event);
		in->time = libinput_event_pointer_get_time(p);
		in->at_x = libinput_event_pointer_get_absolute_x_transformed(p, 65536) / 65536;
		in->at_y = libinput_event_pointer_get_absolute_y_transformed(p, 65536) / 65536;
		return true;
	case LIBINPUT_EVENT_POINTER_BUTTON:
		p = libinput_event_get_pointer_event(event);
		in->time = libinput_event_pointer_get_time(p);
		in->key = libinput_event_pointer_get_button(p);
		in->state = libinput_event_pointer_get_button_state(p);
		return true;
	case LIBINPUT_EVENT_POINTER_SCROLL_WHEEL:
	case LIBINPUT_EVENT_POINTER_SCROLL_FINGER:
	case LIBINPUT_EVENT_POINTER_SCROLL_CONTINUOUS:
		p = libinput_event_get_pointer_event(event);
		in->time = libinput_event_pointer_get_time(p);
		in->source = in->type == LIBINPUT_EVENT_POINTER_SCROLL_WHEEL ? WL_POINTER_AXIS_SOURCE_WHEEL :
		             in->type == LIBINPUT_EVENT_POINTER_SCROLL_FINGER ? WL_POINTER_AXIS_SOURCE_FINGER :
		             WL_POINTER_AXIS_SOURCE_CONTINUOUS;
		read_axis(p, in, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL, 0);
		read_axis(p, in, LIBINPUT_POINTER_AXIS_SCROLL_HORIZONTAL, 1);
		return true;
	case LIBINPUT_EVENT_TOUCH_DOWN:
	case LIBINPUT_EVENT_TOUCH_MOTION:
		t = libinput_event_get_touch_event(event);
		in->at_x = libinput_event_touch_get_x_transformed(t, 65536) / 65536;
		in->at_y = libinput_event_touch_get_y_transformed(t, 65536) / 65536;
		in->time = libinput_event_touch_get_time(t);
		in->slot = libinput_event_touch_get_seat_slot(t);
		return true;
	case LIBINPUT_EVENT_TOUCH_UP:
		t = libinput_event_get_touch_event(event);
		in->time = libinput_event_touch_get_time(t);
		in->slot = libinput_event_touch_get_seat_slot(t);
		return true;
	case LIBINPUT_EVENT_TOUCH_FRAME:
	case LIBINPUT_EVENT_TOUCH_CANCEL:
		return true;
	case LIBINPUT_EVENT_SWITCH_TOGGLE:
		s = libinput_event_get_switch_event(event);
		in->state = libinput_event_switch_get_switch_state(s) == LIBINPUT_SWITCH_STATE_ON;
		return libinput_event_switch_get_switch(s) == LIBINPUT_SWITCH_TABLET_MODE;
	default:
		return false;
	}
}

#ifdef ENABLE_DRM
// Control-Alt-Delete and Super-Alt-Escape, by where the keys are: what they mean is for the main thread to say
static void
watch_force_quit(const struct input *in)
{
	enum { CTRL = 1, ALT = 2, SUPER = 4 };
	static uint32_t held;
	uint32_t key = 0;

	switch (in->key) {
	case KEY_LEFTCTRL: key = CTRL; break;
	case KEY_RIGHTCTRL: key = CTRL << 4; break;
	case KEY_LEFTALT: key = ALT; break;
	case KEY_RIGHTALT: key = ALT << 4; break;
	case KEY_LEFTMETA: key = SUPER; break;
	case KEY_RIGHTMETA: key = SUPER << 4; break;
	}
	held = in->state ? held | key : held & ~key;
	key = (held | held >> 4) & 7;
	if (in->state && ((in->key == KEY_DELETE && key == (CTRL | ALT)) || (in->key == KEY_ESC && key == (SUPER | ALT))))
		mouse_expect_answer();
}
#endif

// with the lock held, on the mouse thread where there is one
static void
read_input(void *data)
{
	struct seat *seat = data;
	struct libinput_event *event;
	struct input in, *kept;
	bool any = false;

	if (libinput_dispatch(seat->libinput) != 0) {
		WARNING("libinput_dispatch failed: %s\n", strerror(errno));
		return;
	}
	while ((event = libinput_get_event(seat->libinput))) {
		if (read_event(seat, event, &in)) {
			if ((kept = wl_array_add(&seat->input, sizeof(in)))) {
				*kept = in;
				any = true;
#ifdef ENABLE_DRM
				if (in.type == LIBINPUT_EVENT_KEYBOARD_KEY)
					watch_force_quit(&in);
#endif
			} else if (in.device) {
				libinput_device_unref(in.device);
			}
		}
		libinput_event_destroy(event);
	}
	if (any) {
		uint64_t one = 1;

		while (write(seat->input_fd, &one, sizeof(one)) < 0 && errno == EINTR);
	}
}

static int
handle_libinput_data(int fd, uint32_t mask, void *data)
{
	(void)fd, (void)mask;
	mouse_lock();
	read_input(data);
	mouse_unlock();
	return 0;
}

static void
handle_device(struct seat *seat, struct input *in)
{
	uint32_t capabilities = 0;

	mouse_lock();
	if (in->type == LIBINPUT_EVENT_DEVICE_ADDED) {
		capabilities = device_capabilities(in->device);
		if (swc.manager->new_device)
			swc.manager->new_device(in->device);
		if (libinput_device_has_capability(in->device, LIBINPUT_DEVICE_CAP_SWITCH) &&
		    libinput_device_switch_has_switch(in->device, LIBINPUT_SWITCH_TABLET_MODE) > 0)
			tablet_has_switch();
	}
#ifdef __linux__
	if (is_touchpad(in->device))
		tablet_touchpad(in->type == LIBINPUT_EVENT_DEVICE_ADDED);
	track_pointer(in->device, in->type == LIBINPUT_EVENT_DEVICE_ADDED);
#endif
	libinput_device_unref(in->device);
	mouse_unlock();
	update_capabilities(seat, capabilities);
}

static void
handle_event(struct seat *seat, struct input *in)
{
	struct screen *screen;
	double x = in->at_x, y = in->at_y;

	switch (in->type) {
	case LIBINPUT_EVENT_DEVICE_ADDED:
	case LIBINPUT_EVENT_DEVICE_REMOVED:
		handle_device(seat, in);
		break;
	case LIBINPUT_EVENT_KEYBOARD_KEY:
		keyboard_handle_key(seat->base.keyboard, in->time, in->key, in->state);
		break;
	case LIBINPUT_EVENT_POINTER_MOTION:
		pointer_handle_accelerated_motion(&seat->pointer, in->time, in->x, in->y, in->raw_x, in->raw_y);
		pointer_handle_frame(&seat->pointer);
		break;
	case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE:
		screen = wl_container_of(swc.screens.next, screen, link);
		screen_point_from_display(screen, &x, &y);
		pointer_handle_absolute_motion(&seat->pointer, in->time, wl_fixed_from_double(x), wl_fixed_from_double(y));
		pointer_handle_frame(&seat->pointer);
		break;
	case LIBINPUT_EVENT_POINTER_BUTTON:
		pointer_handle_button(&seat->pointer, in->time, in->key, in->state);
		// qemu generates GEAR_UP/GEAR_DOWN events on scroll, so pass those through as axis events
		if (in->state == LIBINPUT_BUTTON_STATE_PRESSED && (in->key == BTN_GEAR_DOWN || in->key == BTN_GEAR_UP)) {
			int way = in->key == BTN_GEAR_DOWN ? 1 : -1;

			pointer_handle_axis(&seat->pointer, in->time, WL_POINTER_AXIS_VERTICAL_SCROLL, WL_POINTER_AXIS_SOURCE_WHEEL,
			                    wl_fixed_from_int(10 * way), 120 * way);
		}
		pointer_handle_frame(&seat->pointer);
		break;
	case LIBINPUT_EVENT_POINTER_SCROLL_WHEEL:
	case LIBINPUT_EVENT_POINTER_SCROLL_FINGER:
	case LIBINPUT_EVENT_POINTER_SCROLL_CONTINUOUS:
		for (int i = 0; i < 2; i++)
			if (in->axes[i].there)
				pointer_handle_axis(&seat->pointer, in->time,
				                    i == 0 ? WL_POINTER_AXIS_VERTICAL_SCROLL : WL_POINTER_AXIS_HORIZONTAL_SCROLL,
				                    in->source, in->axes[i].value, in->axes[i].value120);
		pointer_handle_frame(&seat->pointer);
		break;
	case LIBINPUT_EVENT_TOUCH_DOWN:
	case LIBINPUT_EVENT_TOUCH_MOTION:
		// the panel the touchscreen is glued to, whichever way that is mounted
		screen_point_from_display(screen_built_in(), &x, &y);
		if (in->type == LIBINPUT_EVENT_TOUCH_DOWN)
			touch_handle_down(in->time, in->slot, x, y);
		else
			touch_handle_motion(in->time, in->slot, x, y);
		break;
	case LIBINPUT_EVENT_TOUCH_UP:
		touch_handle_up(in->time, in->slot);
		break;
	case LIBINPUT_EVENT_TOUCH_FRAME:
		touch_handle_frame();
		break;
	case LIBINPUT_EVENT_TOUCH_CANCEL:
		touch_handle_cancel();
		break;
	case LIBINPUT_EVENT_SWITCH_TOGGLE:
		tablet_switched(in->state);
		break;
	default:
		break;
	}
}

// what the desktop was doing meanwhile took too long: windows and clicks followed the mouse late
static void
report_delay(const struct input *in)
{
	static uint32_t last;
	uint32_t now = get_time(), late = now - in->time;

	if (!in->time || late < 50 || late > 60000 || now - last < 1000)
		return;
	last = now;
	WARNING("input waited %u ms for the desktop\n", late);
}

static int
handle_input(int fd, uint32_t mask, void *data)
{
	struct seat *seat = data;
	struct wl_array input;
	struct input *in;
	uint64_t count;
	bool used = false, first = true;

	(void)mask;
	while (read(fd, &count, sizeof(count)) < 0 && errno == EINTR);
	mouse_lock();
	input = seat->input;
	wl_array_init(&seat->input);
#ifdef ENABLE_DRM
	mouse_begin();
#endif
	mouse_unlock();

	wl_array_for_each(in, &input) {
		// everything but devices coming and going is somebody at the computer
		if (!in->device) {
			if (first)
				report_delay(in);
			first = false;
			used = true;
		}
		handle_event(seat, in);
	}
	wl_array_release(&input);
#ifdef ENABLE_DRM
	mouse_end(seat->pointer.x, seat->pointer.y);
	mouse_answered();
#endif
	if (used)
		idle_activity();
	return 0;
}

bool
initialize_libinput(struct seat *seat)
{
#ifdef ENABLE_LIBUDEV
	if (!(seat->udev = udev_new())) {
		ERROR("Could not create udev context\n");
		goto error0;
	}

	seat->libinput =
	    libinput_udev_create_context(&libinput_interface, NULL, seat->udev);
#else
	seat->libinput = libinput_netlink_create_context(&libinput_interface, NULL,
	                                                 NETLINK_MASK);
#endif

	if (!seat->libinput) {
		ERROR("Could not create libinput context\n");
		goto error1;
	}

#ifdef ENABLE_LIBUDEV
	if (libinput_udev_assign_seat(seat->libinput, seat->name) != 0) {
		ERROR("Failed to assign seat to libinput context\n");
		goto error2;
	}
#else
	if (libinput_netlink_assign_seat(seat->libinput, seat->name) != 0) {
		ERROR("Failed to assign seat to libinput context\n");
		goto error2;
	}
#endif

	wl_array_init(&seat->input);
	seat->input_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	if (seat->input_fd < 0 ||
	    !(seat->input_source = wl_event_loop_add_fd(swc.event_loop, seat->input_fd, WL_EVENT_READABLE, &handle_input, seat))) {
		ERROR("Could not create event source for input\n");
		goto error2;
	}
#ifdef ENABLE_DRM
	// swc-launch answers on the main thread only
	if (launch_is_shared())
		mouse_set_input(libinput_get_fd(seat->libinput), &read_input, seat);
	else
#endif
	if (!(seat->libinput_source = wl_event_loop_add_fd(swc.event_loop, libinput_get_fd(seat->libinput), WL_EVENT_READABLE,
	                                                   &handle_libinput_data, seat))) {
		ERROR("Could not create event source for libinput\n");
		goto error2;
	}

	if (!swc.active) {
		mouse_lock();
		libinput_suspend(seat->libinput);
		mouse_unlock();
	}
#ifdef __linux__
	watch_input_conf();
#endif

	return true;

error2:
	libinput_unref(seat->libinput);
error1:
#ifdef ENABLE_LIBUDEV
	udev_unref(seat->udev);
error0:
#endif
	return false;
}

struct swc_seat *
seat_create(struct wl_display *display, const char *seat_name)
{
	struct seat *seat;

	seat = calloc(1, sizeof(*seat));
	if (!seat) {
		goto error0;
	}
	seat->name = strdup(seat_name);
	if (!seat->name) {
		ERROR("Could not allocate seat name string\n");
		goto error1;
	}
	seat->global =
	    wl_global_create(display, &wl_seat_interface, 8, seat, &bind_seat);
	if (!seat->global) {
		goto error2;
	}
	seat->capabilities = 0;
	touch_initialize(&seat->pointer);
	wl_list_init(&seat->resources);

	seat->swc_listener.notify = &handle_swc_event;
	wl_signal_add(&swc.event_signal, &seat->swc_listener);

	seat->base.data_device = data_device_create();
	if (!seat->base.data_device) {
		ERROR("Could not initialize data device\n");
		goto error3;
	}
	seat->data_device_listener.notify = &handle_data_device_event;
	wl_signal_add(&seat->base.data_device->event_signal,
	              &seat->data_device_listener);

	seat->base.keyboard = keyboard_create(NULL);
	if (!seat->base.keyboard) {
		ERROR("Could not initialize keyboard\n");
		goto error4;
	}
	seat->keyboard_focus_listener.notify = handle_keyboard_focus_event;
	wl_signal_add(&seat->base.keyboard->focus.event_signal,
	              &seat->keyboard_focus_listener);

	if (!pointer_initialize(&seat->pointer)) {
		ERROR("Could not initialize pointer\n");
		goto error5;
	}
	seat->base.pointer = &seat->pointer;

	if (!initialize_libinput(seat)) {
		goto error6;
	}

	return &seat->base;

error6:
	pointer_finalize(&seat->pointer);
error5:
	keyboard_destroy(seat->base.keyboard);
error4:
	data_device_destroy(seat->base.data_device);
error3:
	wl_global_destroy(seat->global);
error2:
	free(seat->name);
error1:
	free(seat);
error0:
	return NULL;
}

void
seat_destroy(struct swc_seat *seat_base)
{
	struct seat *seat = wl_container_of(seat_base, seat, base);

	struct input *in;

	if (seat->libinput_source)
		wl_event_source_remove(seat->libinput_source);
#ifdef ENABLE_DRM
	mouse_set_input(-1, NULL, NULL);
#endif
	wl_event_source_remove(seat->input_source);
	close(seat->input_fd);
	mouse_lock();
	wl_array_for_each(in, &seat->input)
		if (in->device)
			libinput_device_unref(in->device);
	wl_array_release(&seat->input);
	libinput_unref(seat->libinput);
	mouse_unlock();
#ifdef ENABLE_LIBUDEV
	udev_unref(seat->udev);
#endif

	pointer_finalize(&seat->pointer);
	keyboard_destroy(seat->base.keyboard);
	data_device_destroy(seat->base.data_device);

	wl_global_destroy(seat->global);
	free(seat->name);
	free(seat);
}
