/* swc: libswc/swc.c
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

#include "swc.h"
#include "accessibility.h"
#include "bindings.h"
#include "compositor.h"
#include "data_device_manager.h"
#ifdef ENABLE_DRM
#include "drm.h"
#else
#include "fb.h"
#endif
#include "event.h"
#include "internal.h"
#ifdef ENABLE_DRM
#include "mouse.h"
#endif
#include "kde_decoration.h"
#include "keyboard.h"
#include "launch.h"
#include "layer_shell.h"
#include "output_management.h"
#include "background_effect.h"
#include "tearing.h"
#include "alpha_modifier.h"
#include "viewporter.h"
#ifdef ENABLE_DRM
#include "displays.h"
#endif
#include "fractional_scale.h"
#include "window_position.h"
#include "pointer_constraints.h"
#include "surface_host.h"
#include "pd_decoration.h"
#include "panel_manager.h"
#include "pointer.h"
#include "screen.h"
#include "seat.h"
#include "select.h"
#include "shell.h"
#include "shm.h"
#include "snap.h"
#include "screencopy.h"
#include "session_lock.h"
#include "primary_selection.h"
#include "xdg_activation.h"
#include "idle.h"
#include "subcompositor.h"
#include "tablet.h"
#include "util.h"
#include "window.h"
#include "xdg_decoration.h"
#include "xdg_output.h"
#include "xdg_shell.h"
#ifdef ENABLE_XWAYLAND
#include "xserver.h"
#include "xwayland_shell.h"
#endif

#include <fcntl.h>
#include <unistd.h>

extern struct swc_launch swc_launch;
extern const struct swc_bindings swc_bindings;
extern struct swc_compositor swc_compositor;
#ifdef ENABLE_DRM
extern struct swc_drm swc_drm;
#endif
#ifdef ENABLE_XWAYLAND
extern struct swc_xserver swc_xserver;
#endif

extern struct pointer_handler screens_pointer_handler;

struct swc swc = {
    .bindings = &swc_bindings,
    .compositor = &swc_compositor,
#ifdef ENABLE_DRM
    .drm = &swc_drm,
#endif
#ifdef ENABLE_XWAYLAND
    .xserver = &swc_xserver,
#endif
};

static void
setup_compositor(void)
{
	wl_list_insert(&swc.seat->keyboard->handlers,
	               &swc.bindings->keyboard_handler->link);
	wl_list_insert(&swc.seat->pointer->handlers,
	               &swc.bindings->pointer_handler->link);
	wl_list_insert(&swc.seat->pointer->handlers,
	               &swc.compositor->pointer_handler->link);
	wl_list_insert(&swc.seat->pointer->handlers, &screens_pointer_handler.link);
	// pointer entry no longer focuses a window, a click does (see window_clicked)

	accessibility_initialize();
	screens_update_pointer_region();
}

static void
set_active(bool active)
{
#ifdef ENABLE_DRM
	mouse_lock();
	swc.active = active;
	mouse_unlock();
#else
	swc.active = active;
#endif
}

void
swc_activate(void)
{
	set_active(true);
	send_event(&swc.event_signal, SWC_EVENT_ACTIVATED, NULL);
	if (swc.manager->activate) {
		swc.manager->activate();
	}
}

void
swc_deactivate(void)
{
	set_active(false);
	send_event(&swc.event_signal, SWC_EVENT_DEACTIVATED, NULL);
	if (swc.manager->deactivate) {
		swc.manager->deactivate();
	}
}

EXPORT bool
swc_may_jump(void)
{
#ifdef ENABLE_DRM
	return !mouse_is_locked_here();
#else
	return true;
#endif
}

EXPORT bool
swc_cursor_position(int32_t *x, int32_t *y)
{
	if (x) {
		*x = 0;
	}
	if (y) {
		*y = 0;
	}

	if (!swc.seat || !swc.seat->pointer) {
		return false;
	}

	if (x) {
		*x = swc.seat->pointer->x;
	}
	if (y) {
		*y = swc.seat->pointer->y;
	}

	return true;
}

EXPORT bool
swc_cursor_set_position(int32_t x, int32_t y)
{
	if (!swc.seat || !swc.seat->pointer) {
		return false;
	}

	pointer_handle_absolute_motion(swc.seat->pointer, get_time(),
	                               wl_fixed_from_int(x), wl_fixed_from_int(y));
	pointer_handle_frame(swc.seat->pointer);

	return true;
}

// XNU ignores MSG_DONTWAIT when sending, which is all libwayland passes, so a client that stopped reading
// blocked the compositor and every other application with it
// a program in a sandbox (Flatpak and the like: it sees other files than this one) gets windows, input and sound, but not
// what would let it look at the screen, lock it, or pass for a part of the desktop. The desktop's own programs run outside
struct boxed {
	struct wl_listener destroy;
};

static void
boxed_gone(struct wl_listener *listener, void *data)
{
	struct boxed *boxed = wl_container_of(listener, boxed, destroy);

	(void)data;
	free(boxed);
}

static ssize_t
read_text(const char *path, char *text, size_t size)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return -1;
	n = read(fd, text, size);
	close(fd);
	return n;
}

static bool
in_sandbox(struct wl_client *client)
{
	char path[64], own[256], its[256];
	ssize_t n, m;
	pid_t pid;

	wl_client_get_credentials(client, &pid, NULL, NULL);
	if (pid <= 0)
		return false;
	// a sandbox made without an administrator has users of its own, which everybody may read
	snprintf(path, sizeof(path), "/proc/%d/uid_map", (int)pid);
	n = read_text("/proc/self/uid_map", own, sizeof(own));
	m = read_text(path, its, sizeof(its));
	if (n > 0 && m >= 0 && (n != m || memcmp(own, its, (size_t)n) != 0))
		return true;
	// and files of its own. The kernel does not always tell this one
	snprintf(path, sizeof(path), "/proc/%d/ns/mnt", (int)pid);
	n = readlink("/proc/self/ns/mnt", own, sizeof(own));
	m = readlink(path, its, sizeof(its));
	// one that cannot be told counts as outside: a lock screen that is refused would leave the computer open
	return n > 0 && m > 0 && (n != m || memcmp(own, its, (size_t)n) != 0);
}

static bool
may_see(const struct wl_client *client, const struct wl_global *global, void *data)
{
	static const char *const own[] = {
		"zwlr_screencopy_manager_v1", "zwlr_layer_shell_v1", "zwlr_output_manager_v1", "ext_session_lock_manager_v1",
		"pd_decorator_v1", "pd_surface_host_manager_v1", "pd_window_position_manager_v1",
		"swc_panel_manager", "swc_select", "swc_snap",
	};
	const char *name = wl_global_get_interface(global)->name;

	(void)data;
	// it types, also at the lock screen
	if (strcmp(name, "pd_tablet_v1") == 0)
		return !wl_client_get_destroy_listener((struct wl_client *)client, boxed_gone) && tablet_is_helper(client);
#ifdef ENABLE_XWAYLAND
	// how Xwayland says which surface is which X11 window is between it and this
	if (strcmp(name, "xwayland_shell_v1") == 0)
		return client == swc_xserver.client;
#endif
	if (!wl_client_get_destroy_listener((struct wl_client *)client, boxed_gone))
		return true;
	for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++)
		if (strcmp(name, own[i]) == 0)
			return false;
	return true;
}

static void
handle_client_created(struct wl_listener *listener, void *data)
{
	int fd = wl_client_get_fd(data);

	(void)listener;
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	if (in_sandbox(data)) {
		struct boxed *boxed = calloc(1, sizeof(*boxed));

		if (!boxed) {
			wl_client_destroy(data);
			return;
		}
		boxed->destroy.notify = boxed_gone;
		wl_client_add_destroy_listener(data, &boxed->destroy);
	}
}

static struct wl_listener client_created;

EXPORT bool
swc_initialize(struct wl_display *display, struct wl_event_loop *event_loop,
               const struct swc_manager *manager)
{
	swc.display = display;
	swc.event_loop =
	    event_loop ? event_loop : wl_display_get_event_loop(display);
	swc.manager = manager;
	client_created.notify = handle_client_created;
	wl_display_add_client_created_listener(display, &client_created);
	// a display has one filter, everything that is not for everybody is in this one
	wl_display_set_global_filter(display, may_see, NULL);
	// what a client that stopped reading may be owed before it is cut off, the default 4 KiB is gone in seconds
	wl_display_set_default_max_buffer_size(display, 1 << 20);
	const char *default_seat = "seat0";
	wl_signal_init(&swc.event_signal);

#ifdef ENABLE_DRM
	if (!mouse_start())
		goto error0;
#endif
	if (!launch_initialize()) {
		ERROR("Could not connect to swc-launch\n");
		goto error_mouse;
	}

	if (!
#ifdef ENABLE_DRM
	    drm_initialize()
#else
	    fb_initialize()
#endif
	) {
		ERROR("Could not initialize video backend\n");
		goto error1;
	}

	swc.shm = shm_create(display);
	if (!swc.shm) {
		ERROR("Could not initialize SHM\n");
		goto error2;
	}

	if (!bindings_initialize()) {
		ERROR("Could not initialize bindings\n");
		goto error3;
	}

	swc.subcompositor = subcompositor_create(display);
	if (!swc.subcompositor) {
		ERROR("Could not initialize subcompositor\n");
		goto error4;
	}

	if (!screens_initialize()) {
		ERROR("Could not initialize screens\n");
		goto error5;
	}

	if (!compositor_initialize()) {
		ERROR("Could not initialize compositor\n");
		goto error6;
	}

	swc.data_device_manager = data_device_manager_create(display);
	if (!swc.data_device_manager) {
		ERROR("Could not initialize data device manager\n");
		goto error7;
	}

	swc.seat = seat_create(display, default_seat);
	if (!swc.seat) {
		ERROR("Could not initialize seat\n");
		goto error8;
	}
#if defined(ENABLE_DRM)
	drm_watch_displays();
	// before anything is shown, so nothing moves or changes size at login
	displays_restore();
#endif

	swc.shell = shell_create(display);
	if (!swc.shell) {
		ERROR("Could not initialize shell\n");
		goto error9;
	}

	swc.xdg_shell = xdg_shell_create(display);
	if (!swc.xdg_shell) {
		ERROR("Could not initialize XDG shell\n");
		goto error10;
	}

	swc.xdg_decoration_manager = xdg_decoration_manager_create(display);
	if (!swc.xdg_decoration_manager) {
		ERROR("Could not initialize XDG decoration manager\n");
		goto error11;
	}

	swc.kde_decoration_manager = kde_decoration_manager_create(display);
	if (!swc.kde_decoration_manager) {
		ERROR("Could not initialize KDE decoration manager\n");
		goto error12;
	}

	swc.layer_shell = layer_shell_create(display);
	if (!swc.layer_shell) {
		ERROR("Could not initialize layer shell\n");
		goto error13;
	}

	// display modes for clients, optional like the other extras
	if (!output_management_create(display))
		WARNING("Could not create the output management global\n");

	// optional, without it clients simply get no blur
	swc.background_effect = background_effect_create(display);
	if (!swc.background_effect)
		WARNING("Could not initialize background effects\n");

	// optional, Wine's Wayland driver and others want it
	if (!viewporter_create(display))
		WARNING("Could not create the viewporter global\n");
	// optional, without it every frame waits for the display's refresh
	if (!alpha_modifier_create(display))
		WARNING("Could not create the alpha modifier global\n");

	if (!tearing_control_create(display))
		WARNING("Could not create the tearing control global\n");
	if (!fractional_scale_create(display))
		WARNING("Could not create the fractional scale global\n");

	// optional, without a decorator a window that asked for decorations simply has none
	if (!pd_decoration_create(display))
		WARNING("Could not create the decorator global\n");

	// optional, without it AppKit windows only know the position they asked for
	if (!window_position_create(display))
		WARNING("Could not create the window position global\n");

	// optional, without it games get no pointer lock or relative motion
	if (!pointer_constraints_create(display))
		WARNING("Could not create the pointer constraints globals\n");

	// optional, without it a process can only show surfaces it drew itself
	if (!surface_host_create(display))
		WARNING("Could not create the surface host global\n");

	swc.panel_manager = panel_manager_create(display);
	if (!swc.panel_manager) {
		ERROR("Could not initialize panel manager\n");
		goto error14;
	}

	if (!primary_selection_create(display) || !xdg_activation_create(display) || !idle_create(display))
		WARNING("Could not create the selection, activation and idle globals\n");

	// optional, without it there is no on-screen keyboard
	if (!tablet_create(display))
		WARNING("Could not create the tablet global\n");

	// optional, without it the screen cannot be locked
	if (!session_lock_create(display))
		WARNING("Could not create the session lock global\n");

	if (!screencopy_create(display)) {
		WARNING("Could not offer screen copies\n");
	}
	swc.snap_manager = snap_manager_create(display);
	if (!swc.snap_manager) {
		ERROR("Could not initialize snap manager\n");
		goto error15;
	}

#ifdef ENABLE_XWAYLAND
	// the desktop works without X11 programs
	if (!xserver_initialize())
		WARNING("X11 programs will not run\n");
	else if (!xwayland_shell_create(display))
		WARNING("Could not create the Xwayland shell global\n");
#endif

	swc.select_manager = select_manager_create(display);
	if (!swc.select_manager) {
		ERROR("Could not initialize select manager\n");
		goto error17;
	}

	swc.xdg_output_manager = xdg_output_manager_create(display);
	if (!swc.xdg_output_manager) {
		ERROR("Could not initialize XDG output manager\n");
		goto error17;
	}

	setup_compositor();

#ifdef ENABLE_DARWIN
	/* IOKit mediates display and input access, so Darwin has no launcher
	 * process to deliver the initial VT activation event. */
	swc_activate();
#endif

	return true;

error17:
	wl_global_destroy(swc.select_manager);
	wl_global_destroy(swc.snap_manager);
error15:
	wl_global_destroy(swc.panel_manager);
error14:
	wl_global_destroy(swc.layer_shell);
error13:
	wl_global_destroy(swc.kde_decoration_manager);
error12:
	wl_global_destroy(swc.xdg_decoration_manager);
error11:
	wl_global_destroy(swc.xdg_shell);
error10:
	wl_global_destroy(swc.shell);
error9:
	seat_destroy(swc.seat);
error8:
	wl_global_destroy(swc.data_device_manager);
error7:
	compositor_finalize();
error6:
	screens_finalize();
error5:
	wl_global_destroy(swc.subcompositor);
error4:
	bindings_finalize();
error3:
	shm_destroy(swc.shm);
error2:
#ifdef ENABLE_DRM
	drm_finalize();
#else
	fb_finalize();
#endif
error1:
	launch_finalize();
error_mouse:
#ifdef ENABLE_DRM
	mouse_finalize();
#endif
error0:
	return false;
}

EXPORT bool
swc_has_fences(void)
{
	return wld_gl_has_fences(swc.backend->renderer);
}

EXPORT void
swc_finalize(void)
{
#ifdef ENABLE_DRM
	mouse_stop();
	drm_keep_picture();
#endif
#ifdef ENABLE_XWAYLAND
	xserver_finalize();
#endif
	wl_global_destroy(swc.xdg_output_manager);
	wl_global_destroy(swc.snap_manager);
	wl_global_destroy(swc.select_manager);
	wl_global_destroy(swc.panel_manager);
	if (swc.background_effect)
		wl_global_destroy(swc.background_effect);
	wl_global_destroy(swc.layer_shell);
	wl_global_destroy(swc.xdg_decoration_manager);
	wl_global_destroy(swc.xdg_shell);
	wl_global_destroy(swc.shell);
	seat_destroy(swc.seat);
	wl_global_destroy(swc.data_device_manager);
	compositor_finalize();
	screens_finalize();
	bindings_finalize();
	shm_destroy(swc.shm);
#ifdef ENABLE_DRM
	drm_finalize();
#else
	fb_finalize();
#endif
	launch_finalize();
#ifdef ENABLE_DRM
	mouse_finalize();
#endif
}
