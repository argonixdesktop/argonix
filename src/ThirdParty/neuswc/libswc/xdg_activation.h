// xdg_activation.h - programs bring a window to the front when the user asked for it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_XDG_ACTIVATION_H
#define SWC_XDG_ACTIVATION_H

struct wl_display;
struct wl_global;

struct wl_global *xdg_activation_create(struct wl_display *display);

#endif
