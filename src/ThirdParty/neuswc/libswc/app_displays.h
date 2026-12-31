// app_displays.h - programs that always open on a certain display
// SPDX-License-Identifier: MIT

#ifndef SWC_APP_DISPLAYS_H
#define SWC_APP_DISPLAYS_H

#include "swc.h"

struct screen;
struct window;

// the display chosen for the program of this window. NULL without one, while it is unplugged, and for a dialog, which goes where
// its window is
struct screen *
app_display(struct window *window);
// where a window belongs that may not have been shown yet: on its program's display, or where it is
struct screen *
app_display_or_own(struct window *window);
// a place on one screen as the same place on another, all of it to be seen when it fits
void
move_between_screens(struct swc_rectangle *place, const struct screen *from, const struct screen *to);
struct screen *
screen_around(const struct swc_rectangle *place);

#endif
