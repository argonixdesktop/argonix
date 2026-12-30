// screencopy.h - pictures of a screen for screenshot tools and screen sharing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_SCREENCOPY_H
#define SWC_SCREENCOPY_H

#include <wayland-server.h>

struct screen;

struct wl_global *screencopy_create(struct wl_display *display);
// the screen shows something new, damage is in its own coordinates
void screencopy_repainted(struct screen *screen, pixman_region32_t *damage);
// the pointer moved or changed, which repaints nothing where the hardware draws it
void screencopy_cursor_changed(void);

#endif
