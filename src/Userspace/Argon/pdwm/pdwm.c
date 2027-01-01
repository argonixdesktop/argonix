/*
 * pdwm.c - the window manager half of PureDarwin's compositor.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

/*
 * swc splits a compositor in two: libswc drives hardware, input and surfaces,
 * and a manager decides policy. Policy lives here: AppKit owns window
 * geometry and draws its own frames, so windows float with no compositor
 * border, and no Super bindings are grabbed - Super is Command, and a
 * compositor Super+Q would eat every application's quit shortcut.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <execinfo.h>
#include <setjmp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/ucontext.h>
#include <sys/wait.h>
#include <pthread.h>
#include <sched.h>
#include <fcntl.h>
#include <unistd.h>
#include <wayland-server.h>
#include <swc.h>

struct screen {
	struct swc_screen *swc;
	struct wl_list link;
	struct wl_list windows;
	// its size when its windows were last put in order
	uint32_t width, height;
};

struct window {
	struct swc_window *swc;
	struct screen *screen;
	struct wl_list link;
	bool hidden;
	// has been on screen, so its place is the person's now
	bool shown;
};

static struct wl_display *display;
static struct screen *active_screen;
static struct wl_list screens = { &screens, &screens };
static struct window *focused_window;

static void
focus(struct window *window)
{
	focused_window = window;
	swc_window_focus(window ? window->swc : NULL);
}

// a bar that reserves its space after windows are up pushes any window it covers down below it
static void
screen_usable_geometry_changed(void *data)
{
	struct screen *screen = data;
	struct swc_rectangle usable = screen->swc->usable_geometry, geom;
	struct window *window;
#ifdef __linux__
	// another scale or resolution leaves less room, and windows beyond the edge come back in
	bool resized = screen->width != screen->swc->geometry.width || screen->height != screen->swc->geometry.height;

	screen->width = screen->swc->geometry.width;
	screen->height = screen->swc->geometry.height;
#endif

	wl_list_for_each(window, &screen->windows, link) {
		swc_window_get_geometry(window->swc, &geom);
		// one that fills the screen is meant to be over the bars, also while its picture is not as large yet
		if (swc_window_is_fullscreen(window->swc))
			continue;
		if (geom.y < usable.y && geom.height < screen->swc->geometry.height)
			swc_window_set_position(window->swc, geom.x, usable.y);
#ifdef __linux__
		if (resized && geom.height < screen->swc->geometry.height) {
			int x = geom.x, y = geom.y;
			int right = usable.x + (int)usable.width - (int)geom.width, bottom = usable.y + (int)usable.height - (int)geom.height;

			x = x > right ? right : x;
			x = x < usable.x ? usable.x : x;
			y = y > bottom ? bottom : y;
			y = y < usable.y ? usable.y : y;
			if (x != geom.x || y != geom.y)
				swc_window_set_position(window->swc, x, y);
		}
#endif
	}
}

// an unplugged display. The compositor moves its windows, here they join the main display's in the focus order
static void
screen_destroyed(void *data)
{
	struct screen *screen = data, *heir;
	struct window *window;

	wl_list_remove(&screen->link);
	heir = wl_list_empty(&screens) ? NULL : wl_container_of(screens.next, heir, link);
	wl_list_for_each(window, &screen->windows, link)
		window->screen = heir;
	if (heir)
		wl_list_insert_list(heir->windows.prev, &screen->windows);
	if (active_screen == screen)
		active_screen = heir;
	free(screen);
}

static const struct swc_screen_handler screen_handler = {
    .destroy = &screen_destroyed,
    .usable_geometry_changed = &screen_usable_geometry_changed,
};

// the most recently focused shown window other than this one, the list keeps focus order
static struct window *
next_focus(struct window *window)
{
	struct window *other;

	if (!window->screen)
		return NULL;
	wl_list_for_each(other, &window->screen->windows, link) {
		if (other != window && !other->hidden && !other->swc->no_focus)
			return other;
	}
	return NULL;
}

static void
focus_front(struct window *window)
{
	// the list runs from the most recently focused, so the next window to hand focus to is found first
	if (window->screen) {
		wl_list_remove(&window->link);
		wl_list_insert(&window->screen->windows, &window->link);
	}
	swc_window_raise(window->swc);
	if (!window->swc->no_focus)
		focus(window);
}

static void
window_destroy(void *data)
{
	struct window *window = data;

	// hand focus on so the desktop never ends up with no key window while windows remain
	if (focused_window == window)
		focus(next_focus(window));
	wl_list_remove(&window->link);
	free(window);
}

// AppKit hides a window by dropping its buffer, the keyboard must not stay on it
static void
window_unmapped(void *data)
{
	struct window *window = data;

	window->hidden = true;
	if (focused_window == window)
		focus(next_focus(window));
}

// where a program that cannot say so itself gets its window: over the window it belongs to, or centred a little
// above the middle, a step further down and right for each window already there
static void
place(struct window *window)
{
	struct swc_rectangle area, geom, at;
	struct window *other;
	int32_t x, y, right, bottom;

	// one that says where it goes only takes the display chosen for its program
	if (window->swc->placed) {
		swc_window_to_wanted_screen(window->swc);
		return;
	}
	struct swc_screen *wanted = swc_window_get_wanted_screen(window->swc);

	if (!wanted && !window->screen)
		return;
	area = wanted ? wanted->usable_geometry : window->screen->swc->usable_geometry;
	if (!swc_window_get_geometry(window->swc, &geom) || geom.width >= area.width || geom.height >= area.height) {
		x = area.x + (geom.width < area.width ? (int32_t)(area.width - geom.width) / 2 : 0);
		y = area.y + (geom.height < area.height ? (int32_t)(area.height - geom.height) / 2 : 0);
		swc_window_set_position(window->swc, x, y);
		return;
	}
	right = area.x + (int32_t)(area.width - geom.width);
	bottom = area.y + (int32_t)(area.height - geom.height);
	if (window->swc->parent && swc_window_get_geometry(window->swc->parent, &at)) {
		x = at.x + ((int32_t)at.width - (int32_t)geom.width) / 2;
		y = at.y + ((int32_t)at.height - (int32_t)geom.height) / 3;
	} else {
		x = area.x + (int32_t)(area.width - geom.width) / 2;
		y = area.y + (int32_t)(area.height - geom.height) / 3;
		for (bool again = true; again && x + 26 <= right && y + 26 <= bottom;) {
			again = false;
			if (!window->screen)
				break;
			wl_list_for_each(other, &window->screen->windows, link) {
				if (other == window || other->hidden || !swc_window_get_geometry(other->swc, &at))
					continue;
				if (abs(at.x - x) < 20 && abs(at.y - y) < 40) {
					x += 26;
					y += 26;
					again = true;
					break;
				}
			}
		}
	}
	x = x > right ? right : x;
	y = y > bottom ? bottom : y;
	swc_window_set_position(window->swc, x < area.x ? area.x : x, y < area.y ? area.y : y);
}

static void
window_mapped(void *data)
{
	struct window *window = data;
	bool was_hidden = window->hidden;

	if (!window->shown) {
		window->shown = true;
		place(window);
	}

	window->hidden = false;
	if (was_hidden)
		focus_front(window);
}

// the minimise button, and the Dock that opens the window again
static void
window_minimized(void *data, bool minimized)
{
	if (minimized)
		window_unmapped(data);
	else
		window_mapped(data);
}

static void
window_entered(void *data)
{
	focus_front(data);
}

static void
window_keep_floating(void *data)
{
	struct window *window = data;

	/* A move or resize must not promote the window back into a tiled
	 * layout: the application decides where its windows sit. */
	swc_window_set_stacked(window->swc);
}

static const struct swc_window_handler window_handler = {
    .destroy = &window_destroy,
    .entered = &window_entered,
    .move = &window_keep_floating,
    .resize = &window_keep_floating,
    .unmapped = &window_unmapped,
    .mapped = &window_mapped,
    .minimized = &window_minimized,
};

static void
new_screen(struct swc_screen *swc)
{
	struct screen *screen;

	screen = malloc(sizeof(*screen));
	if (!screen) {
		return;
	}
	screen->swc = swc;
	screen->width = swc->geometry.width;
	screen->height = swc->geometry.height;
	wl_list_init(&screen->windows);
	wl_list_insert(screens.prev, &screen->link);
	swc_screen_set_handler(swc, &screen_handler, screen);
	// new windows start on the first screen, the main display, the client then puts them where it wants
	if (!active_screen)
		active_screen = screen;
}

static void
new_window(struct swc_window *swc)
{
	struct window *window;

	window = malloc(sizeof(*window));
	if (!window) {
		return;
	}
	window->swc = swc;
	window->screen = active_screen;
	window->hidden = false;
	window->shown = false;

	swc_window_set_handler(swc, &window_handler, window);
	swc_window_set_stacked(swc);
	/* Zero width: the frame belongs to AppKit. */
	swc_window_set_border(swc, 0, 0, 0, 0);

	if (active_screen) {
		wl_list_insert(&active_screen->windows, &window->link);
	} else {
		wl_list_init(&window->link);
	}

	// start inside the usable area, below the menu bar's exclusive zone
	if (active_screen) {
		swc_window_set_position(swc, active_screen->swc->usable_geometry.x,
		                        active_screen->swc->usable_geometry.y);
	}

	swc_window_show(swc);
	if (!swc->no_focus)
		focus(window);
}

static void stuck(void);
static const struct swc_manager manager = { .new_screen = &new_screen, .new_window = &new_window, .stuck = &stuck };

// the session log gets where the compositor died, the kernel alone only reports the signal
// A crash while a request of one client is carried out ends that client, not the desktop: every other program goes on.
// It is only tried where the rest can be trusted afterwards, see containable()
static struct wl_client *volatile serving;
static sigjmp_buf rescue;
static volatile sig_atomic_t rescue_ready;
static pthread_t main_thread;
static time_t last_rescue;
static pid_t culprit;

static void
request_heard(void *data, enum wl_protocol_logger_type type, const struct wl_protocol_logger_message *message)
{
	(void)data;
	if (type == WL_PROTOCOL_LOGGER_REQUEST)
		serving = wl_resource_get_client(message->resource);
}

// whether the crash is within a client's request, and whether it left no lock or half-made heap behind
static bool
containable(void *const *frames, int count, bool *requested)
{
	struct timespec now;
	bool trusted = true;

	*requested = false;
	for (int i = 0; i < count; i++) {
		static const char *const heap[] = { "malloc", "free", "cfree", "calloc", "realloc", "reallocarray", "aligned_alloc", "posix_memalign", "abort" };
		Dl_info at;

		if (!dladdr(frames[i], &at) || !at.dli_fname)
			continue;
		// libwayland calls every request, and nothing else here, through libffi
		if (strstr(at.dli_fname, "libffi")) {
			*requested = true;
			break;
		}
		if (strstr(at.dli_fname, "libgallium") || strstr(at.dli_fname, "libEGL") || strstr(at.dli_fname, "libGL") ||
		    strstr(at.dli_fname, "libnvidia") || strstr(at.dli_fname, "libvulkan") || strstr(at.dli_fname, "libgbm"))
			trusted = false;
		for (size_t k = 0; at.dli_sname && k < sizeof(heap) / sizeof(heap[0]); k++)
			if (!strcmp(at.dli_sname, heap[k]))
				trusted = false;
	}
	const char *locked = getenv("ARGON_LOCK_FILE");

	clock_gettime(CLOCK_MONOTONIC, &now);
	// a second one right after the first means the first did damage. A locked screen is never left to a compositor in doubt
	return *requested && trusted && swc_may_jump() && rescue_ready && serving && pthread_equal(pthread_self(), main_thread) &&
	       (last_rescue == 0 || now.tv_sec - last_rescue > 10) && !(locked && access(locked, F_OK) == 0);
}

// says it in the notification centre, as a program of its own so nothing here waits for it
static void
tell_closed(const char *name)
{
	char title[300];

	snprintf(title, sizeof(title), "%s was closed", name);
	char *arguments[] = { "busctl", "--user", "--timeout=5", "--", "call", "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
	                      "org.freedesktop.Notifications", "Notify", "susssasa{sv}i", "Argonix", "0", "dialog-warning", title,
	                      "It caused a problem in the desktop. Your other programs were not affected.", "0", "0", "-1", NULL };
	pid_t pid = fork();

	if (pid == 0) {
		sigset_t none;

		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		// a grandchild, so nobody has to wait for it
		if (fork() == 0)
			execvp(arguments[0], arguments);
		_exit(0);
	}
	if (pid > 0)
		waitpid(pid, NULL, 0);
}

static void
close_culprit(void)
{
	struct wl_client *client = serving;
	char link[64], path[4096] = "";
	pid_t pid = 0;

	serving = NULL;
	wl_client_get_credentials(client, &pid, NULL, NULL);
	snprintf(link, sizeof(link), "/proc/%d/exe", (int)pid);
	ssize_t n = readlink(link, path, sizeof(path) - 1);
	path[n > 0 ? n : 0] = 0;
	const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : "A program";

	fprintf(stderr, "neuswc: %s (%d) is closed for it, the desktop goes on\n", name, (int)pid);
	wl_client_destroy(client);
	// or it would come back with a new connection
	if (pid > 1 && pid != getpid())
		kill(pid, SIGTERM);
	tell_closed(name);
}

static void
crashed(int sig, siginfo_t *info, void *context)
{
	static volatile sig_atomic_t nested;

	if (nested++) {
		signal(sig, SIG_DFL);
		raise(sig);
		return;
	}
	void *frames[48];
	int count = backtrace(frames, 48);
	ucontext_t *uc = context;
	Dl_info at;
	// glibc keeps the registers in an array, Darwin in the thread state
#if defined(__linux__) && defined(__x86_64__)
	void *pc = (void *)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__APPLE__) && defined(__x86_64__)
	void *pc = (void *)uc->uc_mcontext->__ss.__rip;
#elif defined(__APPLE__) && defined(__arm64__)
	void *pc = (void *)uc->uc_mcontext->__ss.__pc;
#else
	void *pc = NULL;
#endif

	fprintf(stderr, "neuswc: signal %d at %p, pc %p\n", sig, info->si_addr, pc);
	if (pc != NULL && dladdr(pc, &at) && at.dli_fname != NULL)
		fprintf(stderr, "  in %s + %#lx\n", at.dli_fname, (long)((char *)pc - (char *)at.dli_fbase));
	for (int i = 0; i < count; i++)
		if (dladdr(frames[i], &at) && at.dli_fname != NULL)
			fprintf(stderr, "  bt%-2d %s + %#lx %s\n", i, at.dli_fname, (long)((char *)frames[i] - (char *)at.dli_fbase), at.dli_sname ? at.dli_sname : "");
	fflush(stderr);
	// what saves the desktop comes before the frame walk, which can fault itself in code built without frame pointers
	bool requested, rescued = sig != SIGABRT && containable(frames, count, &requested);

	if (rescued) {
		struct timespec now;

		clock_gettime(CLOCK_MONOTONIC, &now);
		last_rescue = now.tv_sec;
		rescue_ready = 0;
		nested = 0;
		siglongjmp(rescue, 1);
	}
	// the others may come back to the next compositor, the one that caused it may not
	if (sig != SIGABRT && requested && serving) {
		wl_client_get_credentials(serving, &culprit, NULL, NULL);
		if (culprit > 1 && culprit != getpid())
			kill(culprit, SIGTERM);
	}
	// the handler runs on its own stack, so walk the crashed thread's frame pointers
#if defined(__APPLE__) && defined(__x86_64__)
	void **fp = (void **)uc->uc_mcontext->__ss.__rbp;
#elif defined(__linux__) && defined(__x86_64__)
	void **fp = (void **)uc->uc_mcontext.gregs[REG_RBP];
#else
	void **fp = NULL;
#endif
	for (int i = 0; fp != NULL && i < 32; i++) {
		void *ret = fp[1];

		if (dladdr(ret, &at) && at.dli_sname != NULL)
			fprintf(stderr, "  fp%-2d %s + %ld\n", i, at.dli_sname, (long)((char *)ret - (char *)at.dli_saddr));
		else
			fprintf(stderr, "  fp%-2d %p\n", i, ret);
		if ((void **)fp[0] <= fp)
			break;
		fp = (void **)fp[0];
	}
	if (pc != NULL && dladdr(pc, &at) && at.dli_sname != NULL)
		fprintf(stderr, "  pc %s + %ld (%s)\n", at.dli_sname, (long)((char *)pc - (char *)at.dli_saddr), at.dli_fname);
	for (int i = 0; i < count; i++) {
		if (dladdr(frames[i], &at) && at.dli_sname != NULL)
			fprintf(stderr, "  %2d %s + %ld (%s)\n", i, at.dli_sname, (long)((char *)frames[i] - (char *)at.dli_saddr), at.dli_fname);
		else
			fprintf(stderr, "  %2d %p\n", i, frames[i]);
	}
	fflush(stderr);
	signal(sig, SIG_DFL);
	raise(sig);
}

// Force Quit was asked for and the main thread never hears it, on another thread. When it is stuck in a program's request that
// program is closed as after a crash. Anything else is left to argon-session, which starts the compositor again after a while
static void
stuck(void)
{
	pthread_kill(main_thread, SIGUSR1);
}

static void
interrupted(int sig)
{
	struct timespec now;
	void *frames[48];
	bool requested;

	(void)sig;
	if (!pthread_equal(pthread_self(), main_thread))
		return;
	if (!containable(frames, backtrace(frames, 48), &requested)) {
		static const char no[] = "neuswc: stuck where it cannot be interrupted\n";

		(void)write(2, no, sizeof(no) - 1);
		return;
	}
	clock_gettime(CLOCK_MONOTONIC, &now);
	last_rescue = now.tv_sec;
	rescue_ready = 0;
	siglongjmp(rescue, 1);
}

// shutdown and logout stop the compositor with a signal: the handler only wakes the event loop, which
// leaves wl_display_run so swc_finalize closes the framebuffer and the kernel console gets the display back
static int stop_pipe[2] = { -1, -1 };

static void
stop_signal(int sig)
{
	unsigned char byte = (unsigned char)sig;

	(void)write(stop_pipe[1], &byte, 1);
}

static int
stop_requested(int fd, uint32_t mask, void *data)
{
	unsigned char byte = 0;

	(void)mask;
	(void)data;
	(void)read(fd, &byte, 1);
	fprintf(stderr, "neuswc: signal %d, giving the display back\n", byte);
	wl_display_terminate(display);
	return 0;
}

int
main(int argc, char *argv[])
{
	const char *socket;

	(void)argc;
	(void)argv;

	// a client that quits mid-write must not take the compositor with it
	signal(SIGPIPE, SIG_IGN);

	struct sigaction action = { 0 };
	stack_t altstack = { .ss_sp = malloc(1 << 16), .ss_size = 1 << 16 };

	sigaltstack(&altstack, NULL);
	action.sa_sigaction = crashed;
	action.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigaction(SIGSEGV, &action, NULL);
	sigaction(SIGBUS, &action, NULL);
	sigaction(SIGILL, &action, NULL);
	sigaction(SIGABRT, &action, NULL);
	sigaction(SIGFPE, &action, NULL);

	display = wl_display_create();
	if (!display) {
		return EXIT_FAILURE;
	}

	if (!swc_initialize(display, NULL, &manager)) {
		return EXIT_FAILURE;
	}

	// last, argon-session takes the socket as the sign that all is there, the X display too
	socket = wl_display_add_socket_auto(display);
	if (!socket) {
		swc_finalize();
		return EXIT_FAILURE;
	}
	setenv("WAYLAND_DISPLAY", socket, 1);
	// the session starts the shell once this file names the display, another desktop can hold wayland-0
	const char *ready = getenv("ARGON_DISPLAY_FILE");
	if (ready) {
		char temporary[4096];
		FILE *file;

		snprintf(temporary, sizeof(temporary), "%s.new", ready);
		if ((file = fopen(temporary, "we")) != NULL) {
			fprintf(file, "WAYLAND_DISPLAY=%s\n", socket);
			if (getenv("DISPLAY"))
				fprintf(file, "DISPLAY=%s\n", getenv("DISPLAY"));
			// Chrome takes fences for granted on Wayland and hands over pictures the card was never told to draw. Through X it does not
			if (getenv("DISPLAY") && !swc_has_fences())
				fprintf(file, "ARGONIX_NO_FENCES=1\n");
			fclose(file);
			rename(temporary, ready);
		}
	}

	/* Deliberately no swc_add_binding calls: every key belongs to the
	 * focused application. */

	// a pipe and a plain handler, not wl_event_loop_add_signal: that blocks the signal, and the
	// signalfd PureDarwin's epoll shim offers only hears signals that are delivered
	struct wl_event_source *stop_source = NULL;
	if (pipe(stop_pipe) == 0) {
		for (int i = 0; i < 2; i++) {
			fcntl(stop_pipe[i], F_SETFD, FD_CLOEXEC);
			fcntl(stop_pipe[i], F_SETFL, fcntl(stop_pipe[i], F_GETFL) | O_NONBLOCK);
		}
		stop_source = wl_event_loop_add_fd(wl_display_get_event_loop(display), stop_pipe[0],
		                                   WL_EVENT_READABLE, stop_requested, NULL);
	}
	if (stop_source) {
		struct sigaction stop = { 0 };

		stop.sa_handler = stop_signal;
		sigemptyset(&stop.sa_mask);
		sigaction(SIGTERM, &stop, NULL);
		sigaction(SIGINT, &stop, NULL);
		sigaction(SIGHUP, &stop, NULL);
	}

	{
		// loads the unwinder now, in a crash there may be no memory to do it with
		void *frame[4];

		backtrace(frame, 4);
	}
	main_thread = pthread_self();
	struct sigaction hurry = { .sa_handler = interrupted, .sa_flags = SA_RESTART };
	sigaction(SIGUSR1, &hurry, NULL);
	struct wl_protocol_logger *logger = wl_display_add_protocol_logger(display, request_heard, NULL);

	if (sigsetjmp(rescue, 1))
		close_culprit();
	rescue_ready = 1;
#ifdef __linux__
	// ahead of the programs, whose windows it moves, where the login allows it. What it starts is not
	struct sched_param priority = { .sched_priority = 1 };
	sched_setscheduler(0, SCHED_RR | SCHED_RESET_ON_FORK, &priority);
	// and the last to go when memory runs out, every window hangs on it
	int memory = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
	if (memory >= 0) {
		(void)write(memory, "-600", 4);
		close(memory);
	}
#endif
	wl_display_run(display);
	rescue_ready = 0;
	if (logger)
		wl_protocol_logger_destroy(logger);
	if (stop_source) {
		signal(SIGTERM, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		signal(SIGHUP, SIG_DFL);
		wl_event_source_remove(stop_source);
	}
	swc_finalize();
	wl_display_destroy(display);

	return EXIT_SUCCESS;
}
