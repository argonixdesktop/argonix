// gpu.h - which GPU draws the desktop, and what happens when it fails
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_GPU_H
#define SWC_GPU_H

#include <stdbool.h>

struct wld_context;
struct wld_renderer;

// the renderer to start with, for a display on display_node. NULL when even the CPU cannot draw
struct wld_renderer *gpu_initialize(struct wld_context *context, const char *display_node);
void gpu_finalize(void);
// a GPU draws or may again later
bool gpu_may_draw(void);
// takes requests once the event loop runs, and lets programs hand over GPU buffers
void gpu_start(void);
// after a frame: true when the renderer failed and swc.backend has another now, the frame is to be drawn again
bool gpu_check(void);

#endif
