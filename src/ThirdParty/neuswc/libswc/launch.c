/* swc: libswc/launch.c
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

#include "launch.h"
#include "event.h"
#include "internal.h"
#ifdef ENABLE_DRM
#include "mouse.h"
#endif
#include "launch/protocol.h"
#include "util.h"

#include <fcntl.h>
#ifdef ENABLE_LIBSEAT
#include <errno.h>
#include <libseat.h>
#include <string.h>
#endif
#include <sys/uio.h>
#include <unistd.h>
#include <wayland-server.h>

#ifndef ENABLE_DRM
#define mouse_lock() ((void)0)
#define mouse_unlock() ((void)0)
#endif

#ifdef ENABLE_DARWIN

bool
launch_initialize(void)
{
	return true;
}

void
launch_finalize(void)
{
}

int
launch_open_device(const char *path, int flags)
{
	return open(path, flags);
}

void
launch_close_device(int fd)
{
	close(fd);
}

bool
launch_activate_vt(unsigned vt)
{
	(void)vt;
	return false;
}

#else

static struct {
	int socket;
	struct wl_event_source *source;
	uint32_t next_serial;
#ifdef ENABLE_LIBSEAT
	// logind or seatd hands out the devices instead of a setuid launcher, seat is NULL under swc-launch
	struct libseat *seat;
	bool enabled, running;
	struct {
		int fd, id;
	} devices[128];
	int device_count;
#endif
} launch;

#ifdef ENABLE_LIBSEAT
static void
seat_enabled(struct libseat *seat, void *data)
{
	(void)seat;
	(void)data;
	launch.enabled = true;
	// the first one comes while the compositor is still being built, start_running answers that
	if (launch.running)
		swc_activate();
}

static void
seat_disabled(struct libseat *seat, void *data)
{
	(void)data;
	launch.enabled = false;
	if (launch.running)
		swc_deactivate();
	libseat_disable_seat(seat);
}

static const struct libseat_seat_listener seat_listener = {
	.enable_seat = seat_enabled,
	.disable_seat = seat_disabled,
};

static int
handle_seat(int fd, uint32_t mask, void *data)
{
	(void)fd;
	(void)mask;
	(void)data;
	mouse_lock();
	int handled = libseat_dispatch(launch.seat, 0);
	mouse_unlock();
	if (handled == -1) {
		ERROR("Lost the seat: %s\n", strerror(errno));
		wl_display_terminate(swc.display);
	}
	return 1;
}

static void
start_running(void *data)
{
	(void)data;
	launch.running = true;
	if (launch.enabled)
		swc_activate();
}

static bool
seat_initialize(void)
{
	libseat_set_log_level(LIBSEAT_LOG_LEVEL_ERROR);
	launch.seat = libseat_open_seat(&seat_listener, NULL);
	if (!launch.seat) {
		ERROR("Could not open a seat: %s\n", strerror(errno));
		return false;
	}
	for (int tries = 0; !launch.enabled && tries < 50; tries++) {
		if (libseat_dispatch(launch.seat, 100) == -1)
			break;
	}
	if (!launch.enabled) {
		ERROR("The seat is not active, is this session in the foreground?\n");
		libseat_close_seat(launch.seat);
		launch.seat = NULL;
		return false;
	}
	launch.source = wl_event_loop_add_fd(swc.event_loop, libseat_get_fd(launch.seat), WL_EVENT_READABLE, handle_seat, NULL);
	wl_event_loop_add_idle(swc.event_loop, start_running, NULL);
	return launch.source != NULL;
}
#endif

static bool
handle_event(struct swc_launch_event *event)
{
	switch (event->type) {
	case SWC_LAUNCH_EVENT_ACTIVATE:
		swc_activate();
		break;
	case SWC_LAUNCH_EVENT_DEACTIVATE:
		swc_deactivate();
		break;
	default:
		return false;
	}

	return true;
}

static int
handle_data(int fd, uint32_t mask, void *data)
{
	struct swc_launch_event event;
	struct iovec iov[1] = {
	    {.iov_base = &event, .iov_len = sizeof(event)},
	};

	if (receive_fd(fd, NULL, iov, 1) != -1) {
		handle_event(&event);
	}
	return 1;
}

bool
launch_initialize(void)
{
	char *socket_string, *end;

	if (!(socket_string = getenv(SWC_LAUNCH_SOCKET_ENV))) {
#ifdef ENABLE_LIBSEAT
		return seat_initialize();
#endif
		return false;
	}

	launch.socket = strtol(socket_string, &end, 10);
	if (*end != '\0') {
		return false;
	}

	unsetenv(SWC_LAUNCH_SOCKET_ENV);
	if (fcntl(launch.socket, F_SETFD, FD_CLOEXEC) < 0) {
		return false;
	}

	launch.source = wl_event_loop_add_fd(swc.event_loop, launch.socket,
	                                     WL_EVENT_READABLE, &handle_data, NULL);
	if (!launch.source) {
		return false;
	}

	return true;
}

void
launch_finalize(void)
{
	wl_event_source_remove(launch.source);
#ifdef ENABLE_LIBSEAT
	if (launch.seat) {
		while (launch.device_count > 0)
			launch_close_device(launch.devices[0].fd);
		libseat_close_seat(launch.seat);
		launch.seat = NULL;
		return;
	}
#endif
	close(launch.socket);
}

static bool
send_request(struct swc_launch_request *request, const void *data, size_t size,
             struct swc_launch_event *event, int out_fd, int *in_fd)
{
	struct iovec request_iov[2] = {
	    {.iov_base = request, .iov_len = sizeof(*request)},
	    {.iov_base = (void *)data, .iov_len = size},
	};
	struct iovec response_iov[1] = {
	    {.iov_base = event, .iov_len = sizeof(*event)},
	};

	request->serial = ++launch.next_serial;

	if (send_fd(launch.socket, out_fd, request_iov, 1 + (size > 0)) == -1) {
		return false;
	}

	while (receive_fd(launch.socket, in_fd, response_iov, 1) != -1) {
		if (event->type == SWC_LAUNCH_EVENT_RESPONSE &&
		    event->serial == request->serial) {
			return true;
		}
		handle_event(event);
	}

	return false;
}

bool
launch_is_shared(void)
{
#ifdef ENABLE_LIBSEAT
	return launch.seat != NULL;
#else
	return false;
#endif
}

static int
open_device(const char *path, int flags)
{
	struct swc_launch_request request;
	struct swc_launch_event response;
	int fd;

#ifdef ENABLE_LIBSEAT
	if (launch.seat) {
		int id;

		if (launch.device_count == ARRAY_LENGTH(launch.devices))
			return -1;
		id = libseat_open_device(launch.seat, path, &fd);
		if (id == -1)
			return -1;
		// a render node or an evdev node opened by the seat manager blocks, libinput needs it not to
		if (flags & O_NONBLOCK)
			fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
		launch.devices[launch.device_count].fd = fd;
		launch.devices[launch.device_count++].id = id;
		return fd;
	}
#endif
	request.type = SWC_LAUNCH_REQUEST_OPEN_DEVICE;
	request.flags = flags;

	if (!send_request(&request, path, strlen(path) + 1, &response, -1, &fd)) {
		return -1;
	}

	return fd;
}

int
launch_open_device(const char *path, int flags)
{
	int fd;

	mouse_lock();
	fd = open_device(path, flags);
	mouse_unlock();
	return fd;
}

void
launch_close_device(int fd)
{
	mouse_lock();
#ifdef ENABLE_LIBSEAT
	for (int i = 0; launch.seat && i < launch.device_count; i++) {
		if (launch.devices[i].fd != fd)
			continue;
		libseat_close_device(launch.seat, launch.devices[i].id);
		launch.devices[i] = launch.devices[--launch.device_count];
		break;
	}
#endif
	close(fd);
	mouse_unlock();
}

bool
launch_activate_vt(unsigned vt)
{
	struct swc_launch_request request;
	struct swc_launch_event response;

#ifdef ENABLE_LIBSEAT
	if (launch.seat) {
		mouse_lock();
		int switched = libseat_switch_session(launch.seat, (int)vt);
		mouse_unlock();
		return switched == 0;
	}
#endif

	request.type = SWC_LAUNCH_REQUEST_ACTIVATE_VT;
	request.vt = vt;

	if (!send_request(&request, NULL, 0, &response, -1, NULL)) {
		return false;
	}

	return response.success;
}

#endif
