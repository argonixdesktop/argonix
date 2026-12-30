// primary_selection.h - the text selected last, pasted with the middle button
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_PRIMARY_SELECTION_H
#define SWC_PRIMARY_SELECTION_H

struct wl_client;
struct wl_display;
struct wl_global;

struct wl_global *primary_selection_create(struct wl_display *display);
// the client has the keyboard now
void primary_selection_offer(struct wl_client *client);

#endif
