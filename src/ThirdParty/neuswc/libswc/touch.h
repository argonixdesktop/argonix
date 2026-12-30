// touch.h - fingers on a touchscreen
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_TOUCH_H
#define SWC_TOUCH_H

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server.h>

struct pointer;

void touch_initialize(struct pointer *pointer);
void touch_bind(struct wl_client *client, uint32_t version, uint32_t id);
// positions are in the compositor's space
void touch_handle_down(uint32_t time, int32_t slot, double x, double y);
void touch_handle_motion(uint32_t time, int32_t slot, double x, double y);
void touch_handle_up(uint32_t time, int32_t slot);
void touch_handle_frame(void);
// the hardware gave up on its touches, or the session lost its devices
void touch_handle_cancel(void);

#endif
