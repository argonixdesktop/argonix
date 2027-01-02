// android.h - the windows of Android programs
// SPDX-License-Identifier: MIT

#ifndef SWC_ANDROID_H
#define SWC_ANDROID_H

#include <stdbool.h>
#include <stdint.h>

struct surface;
struct window;
struct wl_client;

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
// Whether it is Waydroid, before its window has a name. NAMED when one of its windows has said so.
// Waydroid waits for the answer to each new window with its windows locked. Told in that moment that the window has the keyboard, it asks
// Android's window manager, which may just be waiting for the same lock: all of Android hangs. So the keyboard comes with the first picture
bool
android_client(struct wl_client *client, bool named);
// and goes behind the window it was behind, or stays minimized, and the one that had the keyboard keeps it: nobody asked for it to come to the front
void
android_behind(struct window *window);
// Its window is on the screen for the first time. True when it was given a size, which is then not looked at again
bool
android_opened(struct window *window);
// so an edge that is dragged shows where it would be, and the program hears of it once, at the end
void
android_drag(struct window *window, uint32_t width, uint32_t height);
void
android_drop(struct window *window, bool apply);
// the window went elsewhere, or came to be
void
android_moved(struct window *window);

#endif
