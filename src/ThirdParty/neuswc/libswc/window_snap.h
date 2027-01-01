// window_snap.h - windows put into a half, a quarter or the whole of a screen, by dragging them to its edge or by keys
// SPDX-License-Identifier: MIT

#ifndef SWC_WINDOW_SNAP_H
#define SWC_WINDOW_SNAP_H

#include <stdbool.h>
#include <stdint.h>

#include "swc.h"

struct screen;
struct window;

// the screen the middle of the window is on, else the main one. NULL without any
struct screen *
window_screen(struct window *window);

// the size and place a snapped window goes back to is remembered at the first snap
void
window_snap(struct window *window, uint32_t edges, struct swc_rectangle area);
// no longer snapped, it stays as it is
void
window_unsnap(struct window *window);
// the pointer moved with the window, and let go of it. True while the window should stay where it is
bool
window_snap_drag(struct window *window, int32_t x, int32_t y);
void
window_snap_drop(struct window *window, int32_t x, int32_t y);
// the drag is over without a drop
void
window_snap_cancel(struct window *window);
// a maximized window is dragged away, and gets its old size back under the pointer
void
window_snap_unzoom(struct window *window);
// the client answered with a picture of another size
void
window_snap_resized(struct window *window, uint32_t old_width);

// a window that just opened is made to fit between the bars of its screen, and moved so that nothing of it is past the edge
void window_fit(struct window *window);

// the same for one its program made larger, so that it is past an edge it was not past before
void window_fit_grown(struct window *window);
// a bar or the Dock takes more or less room
void
window_snap_usable_area_changed(void);
void
window_snap_initialize(void);

#endif
