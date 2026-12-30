#include "mouse.h"
#include "internal.h"
#include "plane.h"
#include "pointer.h"
#include "primary_plane.h"
#include "screen.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

// more movements than this are added up, the main thread is stuck
#define MOST_MOVES 4096

struct move {
	wl_fixed_t dx, dy;
};

static struct {
	pthread_mutex_t lock;
	pthread_t thread;
	bool running, stop;
	struct wl_event_loop *loop;
	struct wl_event_source *told_source, *answer_timer;
	int wake, told;

	int input;
	void (*read)(void *data);
	void *read_data;

	wl_fixed_t x, y;
	pixman_region32_t region;
	struct wl_list planes;
	// what the main thread has not handled yet, the first ones it is at right now
	struct move moves[MOST_MOVES];
	int count, taken;
	bool busy, hold;
} mouse = { .wake = -1, .told = -1, .input = -1 };

// how often this thread has the lock or is about to: a signal can come at any point of it
static __thread volatile int mine;

void
mouse_lock(void)
{
	mine++;
	pthread_mutex_lock(&mouse.lock);
}

void
mouse_unlock(void)
{
	pthread_mutex_unlock(&mouse.lock);
	mine--;
}

bool
mouse_is_locked_here(void)
{
	return mine > 0;
}

struct wl_event_loop *
mouse_loop(void)
{
	return mouse.loop;
}

static void
signal_fd(int fd)
{
	uint64_t one = 1;

	while (write(fd, &one, sizeof(one)) < 0 && errno == EINTR);
}

static void
clear_fd(int fd)
{
	uint64_t count;

	while (read(fd, &count, sizeof(count)) < 0 && errno == EINTR);
}

static int
handle_no_answer(void *data)
{
	(void)data;
	ERROR("The desktop does not hear Force Quit\n");
	if (swc.manager->stuck)
		swc.manager->stuck();
	return 0;
}

void
mouse_expect_answer(void)
{
	if (!mouse.answer_timer)
		mouse.answer_timer = wl_event_loop_add_timer(mouse.loop, &handle_no_answer, NULL);
	if (mouse.answer_timer)
		wl_event_source_timer_update(mouse.answer_timer, 2000);
}

void
mouse_answered(void)
{
	mouse_lock();
	if (mouse.answer_timer)
		wl_event_source_timer_update(mouse.answer_timer, 0);
	mouse_unlock();
}

static void *
run(void *data)
{
	struct sched_param priority = { .sched_priority = 2 };

	(void)data;
	// ahead of every program where that is allowed. It is asleep nearly all of the time
	sched_setscheduler(0, SCHED_RR | SCHED_RESET_ON_FORK, &priority);
	for (;;) {
		struct pollfd p[3] = { { .fd = mouse.wake, .events = POLLIN },
			               { .fd = wl_event_loop_get_fd(mouse.loop), .events = POLLIN },
			               { .events = POLLIN } };

		mouse_lock();
		p[2].fd = mouse.input;
		mouse_unlock();
		if (poll(p, ARRAY_LENGTH(p), -1) < 0)
			continue;
		mouse_lock();
		if (p[0].revents)
			clear_fd(mouse.wake);
		if (mouse.stop) {
			mouse_unlock();
			return NULL;
		}
		// another may have taken its place meanwhile
		if (p[2].revents && p[2].fd == mouse.input) {
			if (p[2].revents & POLLIN) {
				mouse.read(mouse.read_data);
			} else {
				ERROR("The input devices are gone\n");
				mouse.input = -1;
			}
		}
		wl_event_loop_dispatch(mouse.loop, 0);
		mouse_unlock();
	}
}

static int
handle_told(int fd, uint32_t mask, void *data)
{
	(void)fd, (void)mask, (void)data;
	mouse_handle_told();
	return 0;
}

bool
mouse_start(void)
{
	pthread_mutexattr_t attr;
	sigset_t all, was;
	int error;

	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT);
	error = pthread_mutex_init(&mouse.lock, &attr);
	pthread_mutexattr_destroy(&attr);
	if (error != 0) {
		ERROR("Could not make the mouse thread's lock: %s\n", strerror(error));
		return false;
	}
	wl_list_init(&mouse.planes);
	pixman_region32_init(&mouse.region);
	mouse.wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	mouse.told = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	mouse.loop = wl_event_loop_create();
	if (mouse.wake < 0 || mouse.told < 0 || !mouse.loop ||
	    !(mouse.told_source = wl_event_loop_add_fd(swc.event_loop, mouse.told, WL_EVENT_READABLE, &handle_told, NULL))) {
		ERROR("Could not prepare the mouse thread\n");
		mouse_finalize();
		return false;
	}
	// signals are the main thread's
	sigfillset(&all);
	pthread_sigmask(SIG_SETMASK, &all, &was);
	error = pthread_create(&mouse.thread, NULL, &run, NULL);
	pthread_sigmask(SIG_SETMASK, &was, NULL);
	if (error != 0) {
		ERROR("Could not start the mouse thread: %s\n", strerror(error));
		mouse_finalize();
		return false;
	}
	mouse.running = true;
	pthread_setname_np(mouse.thread, "mouse");
	return true;
}

void
mouse_stop(void)
{
	if (!mouse.running)
		return;
	mouse_lock();
	mouse.stop = true;
	mouse_unlock();
	signal_fd(mouse.wake);
	pthread_join(mouse.thread, NULL);
	mouse.running = false;
}

void
mouse_finalize(void)
{
	mouse_stop();
	if (mouse.told_source)
		wl_event_source_remove(mouse.told_source);
	if (mouse.answer_timer)
		wl_event_source_remove(mouse.answer_timer);
	mouse.answer_timer = NULL;
	if (mouse.loop)
		wl_event_loop_destroy(mouse.loop);
	if (mouse.wake >= 0)
		close(mouse.wake);
	if (mouse.told >= 0)
		close(mouse.told);
	mouse.told_source = NULL;
	mouse.loop = NULL;
	mouse.wake = mouse.told = -1;
	pixman_region32_fini(&mouse.region);
}

void
mouse_set_input(int fd, void (*read)(void *data), void *data)
{
	mouse_lock();
	mouse.input = fd;
	mouse.read = read;
	mouse.read_data = data;
	mouse_unlock();
	signal_fd(mouse.wake);
}

void
mouse_tell(void)
{
	signal_fd(mouse.told);
}

int
mouse_told_fd(void)
{
	return mouse.told;
}

void
mouse_handle_told(void)
{
	struct screen *screen, *next;

	clear_fd(mouse.told);
	wl_list_for_each_safe(screen, next, &swc.screens, link)
		primary_plane_told(&screen->planes.primary);
}

static void
put(wl_fixed_t x, wl_fixed_t y)
{
	struct plane *plane;

	mouse.x = x;
	mouse.y = y;
	wl_list_for_each(plane, &mouse.planes, mouse_link)
		plane_follow(plane);
}

// from where the main thread has the pointer
static void
put_after(wl_fixed_t x, wl_fixed_t y)
{
	for (int i = 0; !mouse.hold && i < mouse.count; i++) {
		wl_fixed_t to_x = x + mouse.moves[i].dx, to_y = y + mouse.moves[i].dy;

		if (pointer_clip(&mouse.region, x, y, &to_x, &to_y))
			x = to_x, y = to_y;
	}
	put(x, y);
}

void
mouse_moved(wl_fixed_t dx, wl_fixed_t dy)
{
	wl_fixed_t x = mouse.x + dx, y = mouse.y + dy;

	if (mouse.count < MOST_MOVES) {
		mouse.moves[mouse.count++] = (struct move){ dx, dy };
	} else if (mouse.taken < mouse.count) {
		mouse.moves[mouse.count - 1].dx += dx;
		mouse.moves[mouse.count - 1].dy += dy;
	}
	if (!mouse.hold && pointer_clip(&mouse.region, mouse.x, mouse.y, &x, &y))
		put(x, y);
}

void
mouse_begin(void)
{
	mouse.taken = mouse.count;
	mouse.busy = true;
}

void
mouse_end(wl_fixed_t x, wl_fixed_t y)
{
	mouse_lock();
	mouse.count -= mouse.taken;
	memmove(mouse.moves, mouse.moves + mouse.taken, (size_t)mouse.count * sizeof(mouse.moves[0]));
	mouse.taken = 0;
	mouse.busy = false;
	put_after(x, y);
	mouse_unlock();
}

void
mouse_set(wl_fixed_t x, wl_fixed_t y)
{
	mouse_lock();
	// in the middle of the movements the end counts
	if (!mouse.busy)
		put_after(x, y);
	mouse_unlock();
}

void
mouse_hold(bool hold)
{
	mouse_lock();
	mouse.hold = hold;
	mouse_unlock();
}

void
mouse_set_region(pixman_region32_t *region)
{
	mouse_lock();
	pixman_region32_copy(&mouse.region, region);
	mouse_unlock();
}

void
mouse_position(wl_fixed_t *x, wl_fixed_t *y)
{
	*x = mouse.x;
	*y = mouse.y;
}

void
mouse_add_plane(struct plane *plane)
{
	if (wl_list_empty(&plane->mouse_link))
		wl_list_insert(&mouse.planes, &plane->mouse_link);
}
