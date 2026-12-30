// tearing.h - wp-tearing-control-v1: a game asks for its frames at once, not at the display's next refresh
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_TEARING_H
#define SWC_TEARING_H

#include <stdbool.h>

struct wl_display;

bool tearing_control_create(struct wl_display *display);

#endif
