#ifndef SWC_MOUSE_H
#define SWC_MOUSE_H

// The thread that reads the input devices and hands the displays their cursors and finished frames. The main thread draws and
// talks to programs, and however long that takes, the mouse goes on. What both use is only touched with the lock held: libinput,
// the seat manager, and what goes to a display

#include <pixman.h>
#include <stdbool.h>
#include <wayland-server.h>

struct plane;

bool
mouse_start(void);
// the thread is gone, everything else still works
void
mouse_stop(void);
void
mouse_finalize(void);

// may be taken again by the thread that has it. Never hold it while drawing or waiting
void
mouse_lock(void);
void
mouse_unlock(void);

// whether this thread has it. What stops in the middle of that cannot go on
bool
mouse_is_locked_here(void);

// sources in it run on the thread with the lock held, and are added and removed with the lock held
struct wl_event_loop *
mouse_loop(void);
// read runs on the thread with the lock held whenever there is something in fd
void
mouse_set_input(int fd, void (*read)(void *data), void *data);

// on the thread: somebody asks for Force Quit. When the main thread has not even heard of it two seconds later it is stuck
void
mouse_expect_answer(void);
// on the main thread: it has handled its input
void
mouse_answered(void);

// has the main thread look at what became of the displays' frames
void
mouse_tell(void);
int
mouse_told_fd(void);
void
mouse_handle_told(void);

// The cursor is where the main thread last had the pointer, and from there on by every movement it has not handled yet.
// On the thread: the mouse moved, by this much after acceleration
void
mouse_moved(wl_fixed_t dx, wl_fixed_t dy);
// on the main thread, with the lock: it handles all movements up to now, and is done with them
void
mouse_begin(void);
void
mouse_end(wl_fixed_t x, wl_fixed_t y);
// the pointer was put here
void
mouse_set(wl_fixed_t x, wl_fixed_t y);
// a program holds the pointer, only the main thread knows where it may go
void
mouse_hold(bool hold);
void
mouse_set_region(pixman_region32_t *region);
void
mouse_position(wl_fixed_t *x, wl_fixed_t *y);
// the plane shows the cursor from now on
void
mouse_add_plane(struct plane *plane);

#endif
