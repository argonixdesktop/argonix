// idle.h - tells programs when nobody has used the computer for a while
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_IDLE_H
#define SWC_IDLE_H

#include <stdbool.h>

struct wl_display;

bool idle_create(struct wl_display *display);
// a key, the pointer, a finger
void idle_activity(void);

#endif
