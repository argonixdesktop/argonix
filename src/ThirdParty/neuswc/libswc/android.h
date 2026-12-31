// android.h - the windows of Android programs
// SPDX-License-Identifier: MIT

#ifndef SWC_ANDROID_H
#define SWC_ANDROID_H

#include <stdbool.h>
#include <stdint.h>

struct surface;
struct window;

// whether a program that calls itself this is one of Android's
bool
android_app(const char *app_id);
// whether it is Android itself, which learns from a window like that how large its display is
bool
android_itself(const char *app_id);
// the keyboard Android shows on the screen
bool
android_keyboard(const char *app_id);
// the part of the surface that is the program's window, from the region it takes the pointer in. True when that changed
bool
android_cut(struct surface *surface);
// Android is to draw the window this large
void
android_resize(struct window *window, uint32_t width, uint32_t height);
// how large Android's display is to be: no window is larger than the largest display here
void
android_display(int32_t *width, int32_t *height);
// Many programs make their window anew for each size. The new one takes the place of the one that went
void
android_left(struct window *window);
void
android_back(struct window *window);
// so an edge that is dragged shows where it would be, and the program hears of it once, at the end
void
android_drag(struct window *window, uint32_t width, uint32_t height);
void
android_drop(struct window *window, bool apply);
// the window went elsewhere, or came to be
void
android_moved(struct window *window);

#endif
