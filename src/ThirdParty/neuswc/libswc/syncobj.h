// syncobj.h - linux-drm-syncobj-v1: programs say when a buffer is drawn and hear when it is free again
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef SWC_SYNCOBJ_H
#define SWC_SYNCOBJ_H

#include <stdbool.h>
#include <stdint.h>

struct surface;
struct sync_timeline;
struct wl_display;

// a place on a program's timeline, none without one
struct sync_point {
	struct sync_timeline *timeline;
	uint64_t value;
};

#ifdef ENABLE_DRM
// false when the display's card or the kernel cannot
bool syncobj_create(struct wl_display *display);

// to takes what from has, which is none then
void sync_point_move(struct sync_point *to, struct sync_point *from);
void sync_point_clear(struct sync_point *point);
bool sync_point_reached(const struct sync_point *point);
// an eventfd that becomes readable once the point is reached, -1 when there is none to be had
int sync_point_eventfd(const struct sync_point *point);
// tells the program its buffer is free and clears the point. drawn: the GPU may still read from it, the point is reached after that
void sync_point_release(struct sync_point *point, bool drawn);

// a commit's points against its buffer, false when the program broke the protocol and was told
bool syncobj_check_commit(struct surface *surface);
#else
static inline void sync_point_move(struct sync_point *to, struct sync_point *from) { (void)to, (void)from; }
static inline void sync_point_clear(struct sync_point *point) { (void)point; }
static inline bool sync_point_reached(const struct sync_point *point) { (void)point; return true; }
static inline int sync_point_eventfd(const struct sync_point *point) { (void)point; return -1; }
static inline void sync_point_release(struct sync_point *point, bool drawn) { (void)point, (void)drawn; }
static inline bool syncobj_check_commit(struct surface *surface) { (void)surface; return true; }
#endif

#endif
