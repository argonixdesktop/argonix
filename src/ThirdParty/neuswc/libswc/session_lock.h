// session_lock.h - ext-session-lock-v1: while locked only the lock program's surfaces are drawn and get input
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_SESSION_LOCK_H
#define SWC_SESSION_LOCK_H

#include <stdbool.h>
#include <stdint.h>

struct wl_display;
struct compositor_view;
struct screen;

bool session_lock_create(struct wl_display *display);
bool session_locked(void);
// whether a view may be drawn and get input now: every one, or the lock's own while locked
bool session_lock_allows(struct compositor_view *view);
// the on-screen keyboard came or went
void session_lock_make_room(void);
// the keyboard was refused to a view while locked, it gets it on unlock
void session_lock_wants_keyboard(struct compositor_view *view);
// frames made while locked are on these displays
void session_lock_presented(uint32_t screens);
// just locked and nothing to show for it yet: the displays keep their picture, for a moment at most
bool session_lock_holds_picture(void);
void session_lock_screen_resized(struct screen *screen);

#endif
