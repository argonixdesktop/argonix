// alpha_modifier.h - wp-alpha-modifier-v1: a program fades a window without drawing it again
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_ALPHA_MODIFIER_H
#define SWC_ALPHA_MODIFIER_H

#include <stdbool.h>

struct wl_display;

bool alpha_modifier_create(struct wl_display *display);

#endif
